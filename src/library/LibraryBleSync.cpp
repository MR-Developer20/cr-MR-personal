#include "LibraryBleSync.h"

#include <Arduino.h>
#include <Logging.h>

#include <atomic>

#if defined(FREEINK_CAP_BLE_HID_HOST) && FREEINK_CAP_BLE_HID_HOST

#include <BlePageTurner.h>
#include <HalMemory.h>
#include <HalStorage.h>
#include <JwTransfer.h>
#include <Memory.h>
#include <NimBLEDevice.h>
#include <TrustedTime.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "todo/TodoBleSync.h"

namespace librarysync {
namespace {

// Shared with the phone app: docs/library-ble-transfer.md.
const char* const SERVICE_UUID = "0a9f5ae7-7cd0-43bd-8755-dfe8669b17bc";
const char* const REQUEST_UUID = "8d7ea61c-5bdf-4a38-a3f9-733e92c2c5dd";
const char* const DATA_UUID = "c78aaeb6-d25e-41e3-921b-65a6af810450";
const char* const TIME_UUID = "4b0c5256-b866-4f6c-94cf-464fe6857c1e";

// The to-do sync's start thresholds, plus the transfer window and this task's stack.
constexpr size_t START_FREE_BYTES = 49152 + 32768 + jwlib::WINDOW_BYTES + 8192;
constexpr size_t START_LARGEST_BYTES = 32768;
constexpr uint32_t SCAN_MS = 15000;
constexpr uint32_t CONNECT_TIMEOUT_MS = 8000;
constexpr uint32_t DISCONNECT_WAIT_MS = 10000;
constexpr uint32_t WINDOW_TIMEOUT_MS = 8000;
constexpr int WINDOW_ATTEMPTS = 3;
// SdFat writes run on this stack as well as NimBLE client calls.
constexpr uint32_t TASK_STACK_BYTES = 8192;
// iOS grants up to 185 or 251 bytes; asked for at run time, so the other links keep theirs.
constexpr uint16_t LINK_MTU = 251;
// 15 to 30 ms, in 1.25 ms units.
constexpr uint16_t MIN_INTERVAL = 12;
constexpr uint16_t MAX_INTERVAL = 24;

std::atomic<State> gState{State::Idle};
std::atomic<Failure> gFailure{Failure::None};
std::atomic<bool> gCancel{false};
std::atomic<bool> gTaskRunning{false};
std::atomic<bool> gFound{false};
std::atomic<bool> gDisconnected{true};
std::atomic<bool> gStackLeftUp{false};
std::atomic<uint32_t> gReceived{0};
std::atomic<uint32_t> gTotal{0};
std::atomic<uint8_t> gFile{0};
std::atomic<uint8_t> gFiles{0};
std::atomic<uint8_t> gDone{0};

portMUX_TYPE gFoundMux = portMUX_INITIALIZER_UNLOCKED;
NimBLEAddress gPhoneAddr;

// Guards the client's lifetime, and the window the notifications fill.
SemaphoreHandle_t gClientMutex = nullptr;
SemaphoreHandle_t gWindowMutex = nullptr;
NimBLEClient* gClient = nullptr;
jwlib::Window gWindow;

class ScanCallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* device) override {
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
    LOG_ERR("LIB", "Connect failed: %d", reason);
    gDisconnected.store(true);
  }
  void onDisconnect(NimBLEClient*, int reason) override {
    LOG_DBG("LIB", "Disconnected: %d", reason);
    gDisconnected.store(true);
  }
} gClientCallbacks;

// Runs on NimBLE's host task.
void onData(NimBLERemoteCharacteristic*, uint8_t* data, size_t length, bool) {
  xSemaphoreTake(gWindowMutex, portMAX_DELAY);
  gWindow.feed(data, length);
  xSemaphoreGive(gWindowMutex);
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

// One connection's characteristics and buffers.
struct Link {
  NimBLERemoteCharacteristic* request = nullptr;
  uint8_t* buffer = nullptr;  // WINDOW_BYTES

  bool send(const jwlib::Op op, const uint32_t offset, const uint32_t length, const char* name) const {
    uint8_t message[jwlib::MAX_REQUEST_BYTES];
    const size_t size = jwlib::encodeRequest(op, offset, length, name, message);
    return request->writeValue(message, size, true) && gClient->isConnected();
  }

  // Asks for [offset, offset + length) and fills `buffer`. `received` is short only at the
  // end of the file or manifest.
  bool read(const jwlib::Op op, const uint32_t offset, const uint32_t length, const char* name,
            uint32_t& received) const {
    for (int attempt = 0; attempt < WINDOW_ATTEMPTS && !gCancel.load(); ++attempt) {
      xSemaphoreTake(gWindowMutex, portMAX_DELAY);
      gWindow.begin(offset, length, buffer);
      xSemaphoreGive(gWindowMutex);
      if (!send(op, offset, length, name)) break;
      const uint32_t startMs = millis();
      while (!gCancel.load() && !gDisconnected.load() && millis() - startMs < WINDOW_TIMEOUT_MS) {
        xSemaphoreTake(gWindowMutex, portMAX_DELAY);
        const bool complete = gWindow.complete();
        const bool broken = gWindow.broken();
        received = gWindow.received();
        xSemaphoreGive(gWindowMutex);
        if (complete) return true;
        if (broken) break;
        vTaskDelay(pdMS_TO_TICKS(5));
      }
      if (gDisconnected.load()) break;
      LOG_DBG("LIB", "Asking again from %u", static_cast<unsigned>(offset));
    }
    fail(Failure::Connect);
    return false;
  }
};

// Where a manifest entry goes. `part` carries the checksum, so a changed file on the phone
// never resumes onto the bytes of the old one.
void paths(const jwlib::ManifestFile& file, char (&folder)[16], char (&path)[64], char (&part)[80]) {
  snprintf(folder, sizeof(folder), "/jwpub/%c", file.language);
  snprintf(path, sizeof(path), "%s/%s", folder, file.name);
  snprintf(part, sizeof(part), "%s.%08lx.part", path, static_cast<unsigned long>(file.crc));
}

// Unread covers a cancel and a card error: neither says the part is bad.
enum class Check { Match, Mismatch, Unread };

Check checkPart(const char* path, const jwlib::ManifestFile& file, uint8_t* buffer) {
  HalFile in;
  if (!Storage.openFileForRead("LIB", path, in)) return Check::Unread;
  if (in.size() != file.size) return Check::Mismatch;
  uint32_t crc = 0;
  uint32_t left = file.size;
  while (left > 0) {
    if (gCancel.load()) return Check::Unread;
    const int n = in.read(buffer, left < jwlib::WINDOW_BYTES ? left : jwlib::WINDOW_BYTES);
    if (n <= 0) return Check::Unread;
    crc = jwlib::crc32(crc, buffer, static_cast<size_t>(n));
    left -= static_cast<uint32_t>(n);
    vTaskDelay(1);
  }
  return crc == file.crc ? Check::Match : Check::Mismatch;
}

bool receiveFile(const Link& link, const jwlib::ManifestFile& file) {
  char folder[16];
  char path[64];
  char part[80];
  paths(file, folder, path, part);
  if (!Storage.ensureDirectoryExists("/jwpub") || !Storage.ensureDirectoryExists(folder)) {
    fail(Failure::Card);
    return false;
  }

  HalFile out = Storage.open(part, O_RDWR | O_CREAT);
  if (!out) {
    fail(Failure::Card);
    return false;
  }
  uint32_t offset = static_cast<uint32_t>(out.size());
  if (offset > file.size) offset = 0;
  if (!out.truncate(offset) || !out.seekSet(offset)) {
    fail(Failure::Card);
    return false;
  }
  gTotal.store(file.size);
  gReceived.store(offset);
  const uint32_t startMs = millis();
  const uint32_t startOffset = offset;
  while (offset < file.size) {
    const uint32_t left = file.size - offset;
    uint32_t received = 0;
    if (!link.read(jwlib::Op::ReadFile, offset, left < jwlib::WINDOW_BYTES ? left : jwlib::WINDOW_BYTES, file.name,
                   received)) {
      return false;  // the part stays for the next try
    }
    if (received == 0) {
      fail(Failure::Protocol);
      return false;
    }
    if (out.write(link.buffer, received) != received) {
      fail(Failure::Card);
      return false;
    }
    offset += received;
    gReceived.store(offset);
  }
  if (!out.close()) {
    fail(Failure::Card);
    return false;
  }
  const uint32_t elapsedMs = millis() - startMs;
  LOG_INF("LIB", "%s: %u bytes in %u ms (%u B/s), free %u", file.name, static_cast<unsigned>(offset - startOffset),
          static_cast<unsigned>(elapsedMs),
          static_cast<unsigned>(elapsedMs ? (offset - startOffset) * 1000ULL / elapsedMs : 0),
          static_cast<unsigned>(HalMemory::getInternalHeap().freeBytes));
  const Check check = checkPart(part, file, link.buffer);
  if (check == Check::Mismatch) {
    Storage.remove(part);
    fail(Failure::Damaged);
    return false;
  }
  if (check == Check::Unread) {
    fail(gCancel.load() ? Failure::Cancelled : Failure::Card);
    return false;  // the part is kept and checked again next time
  }
  if (!Storage.replaceFile(part, path)) {
    fail(Failure::Card);
    return false;
  }
  return true;
}

// The X4 has no clock chip; see TodoBleSync. adopt() only moves the clock forward.
void adoptPhoneTime(NimBLERemoteCharacteristic* time) {
  if (!time) return;
  const NimBLEAttValue value = time->readValue();
  if (value.length() != 8) return;
  uint64_t bits = 0;
  for (int i = 7; i >= 0; --i) bits = (bits << 8) | value.data()[i];
  trustedtime::adopt(static_cast<int64_t>(bits));
}

bool transfer(Link& link) {
  portENTER_CRITICAL(&gFoundMux);
  const NimBLEAddress addr = gPhoneAddr;
  portEXIT_CRITICAL(&gFoundMux);

  xSemaphoreTake(gClientMutex, portMAX_DELAY);
  gClient = NimBLEDevice::createClient();
  if (gClient) {
    gClient->setClientCallbacks(&gClientCallbacks, false);
    gClient->setConnectTimeout(CONNECT_TIMEOUT_MS);
    gClient->setConnectionParams(MIN_INTERVAL, MAX_INTERVAL, 0, 400);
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
  gDisconnected.store(false);
  if (!gClient->connect(addr)) {
    gDisconnected.store(!gClient->isConnected());
    fail(Failure::Connect);
    return false;
  }
  gClient->setDataLen(LINK_MTU);

  NimBLERemoteService* service = gClient->getService(SERVICE_UUID);
  link.request = service ? service->getCharacteristic(REQUEST_UUID) : nullptr;
  NimBLERemoteCharacteristic* data = service ? service->getCharacteristic(DATA_UUID) : nullptr;
  if (!link.request || !data || !data->subscribe(true, onData)) {
    fail(Failure::Protocol);
    return false;
  }
  adoptPhoneTime(service->getCharacteristic(TIME_UUID));

  uint32_t length = 0;
  if (!link.read(jwlib::Op::ReadManifest, 0, jwlib::MAX_MANIFEST_BYTES, "", length)) return false;
  jwlib::ManifestFile files[jwlib::MAX_MANIFEST_FILES];
  size_t count = 0;
  if (!jwlib::parseManifest({reinterpret_cast<const char*>(link.buffer), length}, files, jwlib::MAX_MANIFEST_FILES,
                            count)) {
    fail(Failure::Protocol);
    return false;
  }

  // What the card already has is reported as received, so the app can say so.
  bool wanted[jwlib::MAX_MANIFEST_FILES] = {};
  uint8_t missing = 0;
  for (size_t i = 0; i < count; ++i) {
    char folder[16];
    char path[64];
    char part[80];
    paths(files[i], folder, path, part);
    wanted[i] = !Storage.exists(path);
    if (wanted[i]) {
      ++missing;
    } else if (!link.send(jwlib::Op::Received, 0, 0, files[i].name)) {
      fail(Failure::Connect);
      return false;
    }
  }
  gFiles.store(missing);
  gState.store(State::Receiving);
  for (size_t i = 0; i < count && !gCancel.load(); ++i) {
    if (!wanted[i]) continue;
    gFile.store(static_cast<uint8_t>(gDone.load() + 1));
    if (!receiveFile(link, files[i])) return false;
    gDone.store(static_cast<uint8_t>(gDone.load() + 1));
    if (!link.send(jwlib::Op::Received, 0, 0, files[i].name)) {
      fail(Failure::Connect);
      return false;
    }
  }
  if (gCancel.load()) {
    fail(Failure::Cancelled);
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
    LOG_ERR("LIB", "Link did not close; leaving the Bluetooth stack up");
    gStackLeftUp.store(true);
  }
}

void transferTask(void*) {
  bool ok = false;
  {
    // The only large buffer: one transfer window, held while the task runs.
    auto buffer = makeUniqueNoThrow<uint8_t[]>(jwlib::WINDOW_BYTES);
    if (!buffer) {
      fail(Failure::LowMemory);
    } else if (!NimBLEDevice::init("CrossPoint")) {
      fail(Failure::RadioStart);
    } else {
      NimBLEDevice::setMTU(LINK_MTU);
      Link link;
      link.buffer = buffer.get();
      ok = findPhone() && transfer(link);
      // A late notification must not reach the buffer once it is freed.
      xSemaphoreTake(gWindowMutex, portMAX_DELAY);
      gWindow.begin(0, 0, nullptr);
      xSemaphoreGive(gWindowMutex);
      teardown();
    }
  }
  gState.store(ok ? State::Done : State::Failed);
  LOG_INF("LIB", "Transfer %s (%u files, failure %d)", ok ? "done" : "failed", static_cast<unsigned>(gDone.load()),
          static_cast<int>(gFailure.load()));
  gTaskRunning.store(false);
  vTaskDelete(nullptr);
}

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
  return true;
}

}  // namespace

bool start() {
  if (gTaskRunning.load()) return false;
  gFailure.store(Failure::None);
  gCancel.store(false);
  gReceived.store(0);
  gTotal.store(0);
  gFile.store(0);
  gFiles.store(0);
  gDone.store(0);
  gState.store(State::Failed);

  const bleturner::Status turner = bleturner::status();
  if (turner.running || turner.stopping || turner.starting || todosync::holdsStack() || !reclaimLeftStack() ||
      NimBLEDevice::isInitialized()) {
    gFailure.store(Failure::RadioBusy);
    return false;
  }
  const auto heap = HalMemory::getInternalHeap();
  if (heap.freeBytes < START_FREE_BYTES || heap.largestBlockBytes < START_LARGEST_BYTES) {
    LOG_ERR("LIB", "Heap too low for BLE: free %u largest %u", static_cast<unsigned>(heap.freeBytes),
            static_cast<unsigned>(heap.largestBlockBytes));
    gFailure.store(Failure::LowMemory);
    return false;
  }
  if (!gClientMutex) gClientMutex = xSemaphoreCreateMutex();
  if (!gWindowMutex) gWindowMutex = xSemaphoreCreateMutex();
  if (!gClientMutex || !gWindowMutex) {
    gFailure.store(Failure::LowMemory);
    return false;
  }

  gState.store(State::Searching);
  gTaskRunning.store(true);
  if (xTaskCreate(transferTask, "library-ble", TASK_STACK_BYTES, nullptr, 3, nullptr) != pdPASS) {
    gTaskRunning.store(false);
    gState.store(State::Failed);
    gFailure.store(Failure::LowMemory);
    return false;
  }
  return true;
}

State state() { return gState.load(); }
Failure failure() { return gFailure.load(); }
Progress progress() { return Progress{gReceived.load(), gTotal.load(), gFile.load(), gFiles.load()}; }
uint8_t receivedFiles() { return gDone.load(); }
void acknowledge() {
  if (!gTaskRunning.load()) gState.store(State::Idle);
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

}  // namespace librarysync

#else

namespace librarysync {
bool start() { return false; }
State state() { return State::Failed; }
Failure failure() { return Failure::Unsupported; }
Progress progress() { return {}; }
uint8_t receivedFiles() { return 0; }
void acknowledge() {}
bool stop(uint32_t) { return true; }
bool active() { return false; }
bool holdsStack() { return false; }
}  // namespace librarysync

#endif
