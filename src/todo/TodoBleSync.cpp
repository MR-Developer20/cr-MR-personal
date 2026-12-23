#include "TodoBleSync.h"

#include <Arduino.h>
#include <Logging.h>

#include <atomic>
#include <string>

#if defined(FREEINK_CAP_BLE_HID_HOST) && FREEINK_CAP_BLE_HID_HOST

#include <BlePageTurner.h>
#include <HalMemory.h>
#include <NimBLEDevice.h>
#include <TrustedTime.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace todosync {
namespace {

// Shared with the phone app: docs/todo-ble-sync.md.
const char* const SERVICE_UUID = "ca2a3609-1492-4843-afbe-645c70fa834c";
const char* const CHANGES_UUID = "39707df4-3491-4935-a4c6-8353e8f91015";
const char* const CURSOR_UUID = "db5882ea-19ac-41b2-8c00-155fb294f1f2";
const char* const CHUNK_UUID = "7dca6923-ef4b-4cb0-9509-68623ddb079a";
// Optional: phone apps without it keep syncing, and what was written here stays pending.
const char* const EDITS_UUID = "65599ddc-2ed6-4fe9-b811-999f51102249";
// Optional: phone apps without it still sync, and the clock is left alone.
const char* const TIME_UUID = "9ba5f1d9-0234-4cf7-8f42-fecddb570ca3";

// The page turner's start thresholds (lib/BlePageTurner/src/RadioPolicy.h): the stack takes
// about 48 KB and needs a 32 KB block before and after it comes up.
constexpr size_t START_FREE_BYTES = 49152 + 32768;
constexpr size_t START_LARGEST_BYTES = 32768;
constexpr uint32_t SCAN_MS = 15000;
constexpr uint32_t CONNECT_TIMEOUT_MS = 8000;
// Teardown waits this long for NimBLE to report the link closed before deleting the client;
// deleting it earlier leaks NimBLE's client slot until reboot.
constexpr uint32_t DISCONNECT_WAIT_MS = 10000;
constexpr uint32_t TASK_STACK_BYTES = 6144;

std::atomic<State> gState{State::Idle};
std::atomic<Failure> gFailure{Failure::None};
std::atomic<bool> gCancel{false};
std::atomic<bool> gTaskRunning{false};
std::atomic<bool> gFound{false};
std::atomic<bool> gDisconnected{true};
std::atomic<bool> gResultReady{false};
// Set when teardown could not close the link, so it left the stack (and gClient) up rather than
// free it under a live connection. stop() and start() free it once the link has closed.
std::atomic<bool> gStackLeftUp{false};

// Written before the task starts, read only by the task.
std::vector<std::string> gChangeMessages;
std::vector<std::string> gEditMessages;
// Written by the task before gResultReady; read by the main loop after it.
todo::SnapshotParser gParser;
bool gEditsSent = false;

portMUX_TYPE gFoundMux = portMUX_INITIALIZER_UNLOCKED;
NimBLEAddress gPhoneAddr;

// Guards the client's lifetime: the task deletes it, stop() may disconnect it.
SemaphoreHandle_t gClientMutex = nullptr;
NimBLEClient* gClient = nullptr;

class ScanCallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* device) override {
    // Parsed once: this runs on NimBLE's host task for every advertisement.
    static const NimBLEUUID service(SERVICE_UUID);
    if (gFound.load() || !device->isConnectable() || !device->isAdvertisingService(service)) return;
    portENTER_CRITICAL(&gFoundMux);
    gPhoneAddr = device->getAddress();
    portEXIT_CRITICAL(&gFoundMux);
    gFound.store(true);
  }
} gScanCallbacks;

class ClientCallbacks : public NimBLEClientCallbacks {
  void onConnectFail(NimBLEClient*, int reason) override {
    LOG_ERR("TODO", "Connect failed: %d", reason);
    gDisconnected.store(true);
  }
  void onDisconnect(NimBLEClient*, int reason) override {
    LOG_DBG("TODO", "Disconnected: %d", reason);
    gDisconnected.store(true);
  }
} gClientCallbacks;

void dropMessages() {
  std::vector<std::string>().swap(gChangeMessages);
  std::vector<std::string>().swap(gEditMessages);
}

void fail(const Failure failure) {
  if (gFailure.load() == Failure::None) gFailure.store(gCancel.load() ? Failure::Cancelled : failure);
}

bool findPhone() {
  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&gScanCallbacks, false);
  scan->setMaxResults(0);
  scan->setActiveScan(true);
  scan->setInterval(160);
  scan->setWindow(160);
  gFound.store(false);
  if (!scan->start(SCAN_MS, false, true)) {
    fail(Failure::RadioStart);
    return false;
  }
  while (!gFound.load() && !gCancel.load() && scan->isScanning()) vTaskDelay(pdMS_TO_TICKS(50));
  if (scan->isScanning()) scan->stop();
  if (!gFound.load()) {
    fail(Failure::NotFound);
    return false;
  }
  return !gCancel.load();
}

bool writeValue(NimBLERemoteCharacteristic* ch, const uint8_t* data, const size_t len) {
  return ch->writeValue(data, len, true) && gClient->isConnected();
}

bool sendAll(NimBLERemoteCharacteristic* ch, const std::vector<std::string>& messages) {
  for (const std::string& message : messages) {
    if (gCancel.load() || !writeValue(ch, reinterpret_cast<const uint8_t*>(message.data()), message.size())) {
      fail(Failure::Connect);
      return false;
    }
  }
  return true;
}

// The X4 has no clock chip and its sleep cuts the battery, so each wake resumes the clock from
// the last time it went to sleep. The phone's clock corrects it; adopt() only moves it forward.
void adoptPhoneTime(NimBLERemoteCharacteristic* time) {
  if (!time) return;
  const NimBLEAttValue value = time->readValue();
  if (value.length() != 8) return;
  // Little-endian signed UTC epoch seconds.
  uint64_t bits = 0;
  for (int i = 7; i >= 0; --i) bits = (bits << 8) | value.data()[i];
  const auto epoch = static_cast<int64_t>(bits);
  trustedtime::adopt(epoch);
  LOG_INF("TODO", "Phone time read: %lld", static_cast<long long>(epoch));
}

bool exchange() {
  portENTER_CRITICAL(&gFoundMux);
  const NimBLEAddress addr = gPhoneAddr;
  portEXIT_CRITICAL(&gFoundMux);

  xSemaphoreTake(gClientMutex, portMAX_DELAY);
  gClient = NimBLEDevice::createClient();
  if (gClient) {
    gClient->setClientCallbacks(&gClientCallbacks, false);
    gClient->setConnectTimeout(CONNECT_TIMEOUT_MS);
  }
  xSemaphoreGive(gClientMutex);
  if (!gClient) {
    fail(Failure::RadioStart);
    return false;
  }
  if (gCancel.load()) {
    fail(Failure::Cancelled);
    return false;
  }
  // Only a link attempt can leave a link to close; the callbacks set it back.
  gDisconnected.store(false);
  if (!gClient->connect(addr)) {
    // connect() returns only once the attempt is over, whether or not a callback said so.
    gDisconnected.store(!gClient->isConnected());
    fail(Failure::Connect);
    return false;
  }
  gState.store(State::Exchanging);

  NimBLERemoteService* service = gClient->getService(SERVICE_UUID);
  NimBLERemoteCharacteristic* changes = service ? service->getCharacteristic(CHANGES_UUID) : nullptr;
  NimBLERemoteCharacteristic* cursor = service ? service->getCharacteristic(CURSOR_UUID) : nullptr;
  NimBLERemoteCharacteristic* chunk = service ? service->getCharacteristic(CHUNK_UUID) : nullptr;
  if (!changes || !cursor || !chunk) {
    fail(Failure::Protocol);
    return false;
  }
  adoptPhoneTime(service->getCharacteristic(TIME_UUID));

  // Edits first: a checkmark can belong to an item the phone does not know yet.
  NimBLERemoteCharacteristic* edits = gEditMessages.empty() ? nullptr : service->getCharacteristic(EDITS_UUID);
  if (edits && !sendAll(edits, gEditMessages)) return false;
  gEditsSent = edits || gEditMessages.empty();
  if (!sendAll(changes, gChangeMessages)) return false;
  dropMessages();  // the phone's list needs the memory

  gParser.reset();
  uint32_t offset = 0;
  while (!gParser.ended()) {
    // Little-endian byte offset into the phone's snapshot; 0 makes it take a fresh one.
    const uint8_t at[4] = {static_cast<uint8_t>(offset), static_cast<uint8_t>(offset >> 8),
                           static_cast<uint8_t>(offset >> 16), static_cast<uint8_t>(offset >> 24)};
    if (gCancel.load() || !writeValue(cursor, at, sizeof(at))) {
      fail(Failure::Connect);
      return false;
    }
    const NimBLEAttValue value = chunk->readValue();
    if (!gClient->isConnected()) {
      fail(Failure::Connect);
      return false;
    }
    if (!gParser.feed(reinterpret_cast<const char*>(value.data()), value.length())) break;
    offset += value.length();
    // A short chunk is the end of the snapshot, whether or not its END line arrived.
    if (value.length() < todo::ATT_VALUE_BYTES) break;
  }
  if (gParser.finish() != todo::SnapshotParser::Error::None) {
    LOG_ERR("TODO", "Snapshot refused: error %d after %u bytes", static_cast<int>(gParser.error()),
            static_cast<unsigned>(offset));
    fail(Failure::Protocol);
    return false;
  }
  return true;
}

void teardown() {
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (scan && scan->isScanning()) scan->stop();
  bool released = true;
  if (gClient) {
    const uint32_t startMs = millis();
    while (!gDisconnected.load() && millis() - startMs < DISCONNECT_WAIT_MS) {
      if (gClient->isConnected()) gClient->disconnect();
      vTaskDelay(pdMS_TO_TICKS(20));
    }
    released = gDisconnected.load();
    if (released) {
      xSemaphoreTake(gClientMutex, portMAX_DELAY);
      NimBLEDevice::deleteClient(gClient);
      gClient = nullptr;
      xSemaphoreGive(gClientMutex);
    }
  }
  if (released) {
    NimBLEDevice::deinit(true);
  } else {
    // Freeing the stack under a live link leaks NimBLE's only client slot until reboot.
    LOG_ERR("TODO", "Link did not close; leaving the Bluetooth stack up");
    gStackLeftUp.store(true);
  }
}

void syncTask(void*) {
  bool ok = false;
  if (NimBLEDevice::init("CrossPoint")) {
    ok = findPhone() && exchange();
    // The parser is the task's alone until gResultReady is set, and untouched after. A failed
    // snapshot gives its memory back now, not at the next sync.
    if (ok) {
      gResultReady.store(true);
    } else {
      gParser = todo::SnapshotParser{};
    }
    teardown();
  } else {
    fail(Failure::RadioStart);
  }
  dropMessages();
  gState.store(ok ? State::Done : State::Failed);
  LOG_INF("TODO", "Sync %s (failure %d)", ok ? "done" : "failed", static_cast<int>(gFailure.load()));
  gTaskRunning.store(false);
  vTaskDelete(nullptr);
}

// Frees a stack teardown left up, once its link has closed. False: it is still up.
bool reclaimLeftStack() {
  if (!gStackLeftUp.load()) return true;
  if (!gDisconnected.load()) {
    if (gClientMutex && xSemaphoreTake(gClientMutex, 0) == pdTRUE) {
      if (gClient && gClient->isConnected()) gClient->disconnect();
      xSemaphoreGive(gClientMutex);
    }
    return false;
  }
  xSemaphoreTake(gClientMutex, portMAX_DELAY);
  if (gClient) NimBLEDevice::deleteClient(gClient);
  gClient = nullptr;
  xSemaphoreGive(gClientMutex);
  NimBLEDevice::deinit(true);
  gStackLeftUp.store(false);
  LOG_INF("TODO", "Freed the Bluetooth stack left up by a sync");
  return true;
}

}  // namespace

bool start(const std::vector<todo::Item>& items) {
  if (gTaskRunning.load()) return false;
  gFailure.store(Failure::None);
  gCancel.store(false);
  // A result no screen took (its visit ended first) is stale by now.
  gResultReady.store(false);
  gParser = todo::SnapshotParser{};
  gState.store(State::Failed);

  const bleturner::Status turner = bleturner::status();
  if (turner.running || turner.stopping || turner.starting || !reclaimLeftStack() || NimBLEDevice::isInitialized()) {
    gFailure.store(Failure::RadioBusy);
    return false;
  }
  // Before the heap check, which then counts them.
  dropMessages();
  size_t next = 0;
  std::string message;
  while (todo::encodeChanges(items, next, todo::ATT_VALUE_BYTES, message)) gChangeMessages.push_back(message);
  next = 0;
  while (todo::encodeEdits(items, next, todo::ATT_VALUE_BYTES, message)) gEditMessages.push_back(message);
  std::string().swap(message);

  const auto heap = HalMemory::getInternalHeap();
  if (heap.freeBytes < START_FREE_BYTES || heap.largestBlockBytes < START_LARGEST_BYTES) {
    LOG_ERR("TODO", "Heap too low for BLE: free %u largest %u", static_cast<unsigned>(heap.freeBytes),
            static_cast<unsigned>(heap.largestBlockBytes));
    dropMessages();
    gFailure.store(Failure::LowMemory);
    return false;
  }
  if (!gClientMutex) gClientMutex = xSemaphoreCreateMutex();
  if (!gClientMutex) {
    dropMessages();
    gFailure.store(Failure::LowMemory);
    return false;
  }

  gState.store(State::Searching);
  gTaskRunning.store(true);
  if (xTaskCreate(syncTask, "todo-sync", TASK_STACK_BYTES, nullptr, 3, nullptr) != pdPASS) {
    gTaskRunning.store(false);
    dropMessages();
    gState.store(State::Failed);
    gFailure.store(Failure::LowMemory);
    return false;
  }
  return true;
}

State state() { return gState.load(); }
Failure failure() { return gFailure.load(); }

// gResultReady is set only after the task's last use of the parser.
bool takeResult(Result& out) {
  if (!gResultReady.exchange(false)) return false;
  out.truncated = gParser.truncated();
  out.items = std::move(gParser.items());
  out.editsSent = gEditsSent;
  gParser = todo::SnapshotParser{};
  gState.store(State::Idle);
  return true;
}

bool stop(const uint32_t timeoutMs) {
  const uint32_t startMs = millis();
  if (!gTaskRunning.load()) {
    while (!reclaimLeftStack()) {
      if (millis() - startMs >= timeoutMs) return false;
      delay(20);
    }
    return true;
  }
  gCancel.store(true);
  if (gClientMutex && xSemaphoreTake(gClientMutex, pdMS_TO_TICKS(timeoutMs)) == pdTRUE) {
    if (gClient) {
      if (gClient->isConnected()) {
        gClient->disconnect();
      } else {
        gClient->cancelConnect();
      }
    }
    xSemaphoreGive(gClientMutex);
  }
  while (gTaskRunning.load() && millis() - startMs < timeoutMs) delay(10);
  return !gTaskRunning.load() && reclaimLeftStack();
}

bool active() { return gTaskRunning.load(); }
bool holdsStack() { return gTaskRunning.load() || gStackLeftUp.load(); }

}  // namespace todosync

#else

namespace todosync {
bool start(const std::vector<todo::Item>&) { return false; }
State state() { return State::Failed; }
Failure failure() { return Failure::Unsupported; }
bool takeResult(Result&) { return false; }
bool stop(uint32_t) { return true; }
bool active() { return false; }
bool holdsStack() { return false; }
}  // namespace todosync

#endif
