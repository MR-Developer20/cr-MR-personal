// InkDeck: a small second firmware for the Xteink X4 (and X3). It boots to an
// app switcher with a Markdown writer, a timer, Bluetooth keyboard pairing and
// a switch back to CrossPoint in the other app slot.

#include <Arduino.h>
#include <BatteryMonitor.h>
#include <BleKeyboardHost.h>
#include <BootSwitch.h>
#include <EInkDisplay.h>
#include <FreeInkUIDisplayTarget.h>
#include <InputManager.h>
#include <PowerManager.h>
#include <SDCardManager.h>
#include <SPI.h>
#include <XteinkDetect.h>
#include <driver/gpio.h>
#include <esp_log.h>
#include <esp_sleep.h>
#include <soc/soc_caps.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "Editor.h"
#include "Notes.h"
#include "TextBuffer.h"
#include "Timer.h"
#include "Views.h"

namespace {

constexpr const char* TAG = "INKDECK";

// Driving GPIO13 low cuts battery power on the X3/X4, so sleep ends in a cold
// boot (as in CrossPoint's lib/hal/HalPowerManager.cpp).
constexpr gpio_num_t kBatteryLatch = GPIO_NUM_13;

constexpr unsigned long kIdleSleepMs = 10UL * 60UL * 1000UL;
constexpr unsigned long kAutosaveMs = 3000;
// Fast refreshes leave ghosting; a half refresh every so often clears it.
constexpr int kFastRefreshesPerClean = 30;
// The editor is used with the device propped up sideways, buttons on the right.
constexpr freeink::ui::Orientation kWriterOrientation = freeink::ui::Orientation::LandscapeCounterClockwise;

using freeink::ui::Orientation;
using inkdeck::views::Hints;
using inkdeck::views::MenuItem;

// The pins are legacy arguments: begin() reads BoardConfig::ACTIVE.display.
constexpr BoardConfig::DisplayPins kX4Display = BoardConfig::XTEINK_X4.display;
EInkDisplay display(kX4Display.sclk, kX4Display.mosi, kX4Display.cs, kX4Display.dc, kX4Display.rst, kX4Display.busy);
InputManager input;
freeink::ui::DisplayTarget* target = nullptr;

// The document lives in .bss for the whole run: 64 KiB, the one big buffer
// InkDeck owns, sized in TextBuffer.h.
inkdeck::TextBuffer document;
inkdeck::Editor editor(document);
inkdeck::Timer timer;

enum class Page { Home, Timer, TimerDone, Notes, Editor, Keyboard, SwitchOs };
Page page = Page::Home;
Page timerReturn = Page::Timer;  // where "Time's up" goes back to

size_t homeSelected = 0;
size_t notesSelected = 0;
size_t keyboardSelected = 0;
std::vector<std::string> noteNames;  // filled on entering the Writer
std::string openNote;                // file name of the note in the editor
bool noteOnCard = false;             // false for a new note until its first save
const char* editorStatus = nullptr;  // footer message that replaces the stats line
constexpr const char* kSaveFailed = "Could not save to the SD card. Back retries";
unsigned long lastKeyMs = 0;
bool pairRequested = false;  // a connect the user started on the Keyboard page  // last keyboard key, to keep slow
                             // refreshes out of typing

char keyboardStatus[64] = "";
uint8_t lastDeviceCount = 0;
bool lastConnected = false;

bool isX3 = false;
bool sdOk = false;
bool needsRender = true;
bool cleanRefresh = true;  // next refresh is a half refresh (page change)
int fastRefreshes = 0;
unsigned long lastActivityMs = 0;
unsigned long lastEditMs = 0;
char lastTimerText[12] = "";

// ---------------------------------------------------------------------------
// Hardware

bool usbConnected() {
  // The X3 uses GPIO20 for I2C, so only the X4 can see USB this way.
  if (isX3 || BoardConfig::ACTIVE.usbDetect < 0) return false;
  return digitalRead(BoardConfig::ACTIVE.usbDetect) == (BoardConfig::ACTIVE.usbDetectActiveHigh ? HIGH : LOW);
}

uint16_t batteryPercent() {
  static BatteryMonitor battery;  // constructed after selectDevice(): reads ACTIVE
  static uint16_t last = 0;
  battery.readPercentageChecked(last);
  return last;
}

void setOrientation(const Orientation orientation) {
  if (target->deviceContext().orientation != orientation) target->setOrientation(orientation);
}

inkdeck::views::Screen screenSize() {
  const freeink::ui::DeviceContext ctx = target->deviceContext();
  return inkdeck::views::Screen{ctx.width, ctx.height};
}

void go(const Page next) {
  page = next;
  needsRender = true;
  cleanRefresh = true;
}

void bleStart() {
  // Once running, the SDK keeps retrying paired keyboards on its own.
  if (!BleHid.isRunning() && !BleHid.begin("InkDeck")) ESP_LOGE(TAG, "Bluetooth did not start");
}

// Turns the keyboard's key into the editor's, or false for keys it ignores.
bool translate(const freeink::KeyEvent& ev, inkdeck::Key& key) {
  using Code = inkdeck::Key::Code;
  using freeink::SpecialKey;
  // Left/right Ctrl and GUI (Cmd on Mac keyboards).
  key.command = (ev.mods & 0x99) != 0;
  key.ch = 0;
  switch (ev.special) {
    case SpecialKey::Enter:
      key.code = Code::Enter;
      return true;
    case SpecialKey::Backspace:
      key.code = Code::Backspace;
      return true;
    case SpecialKey::Tab:
      key.code = Code::Tab;
      return true;
    case SpecialKey::Escape:
      key.code = Code::Escape;
      return true;
    case SpecialKey::Delete:
      key.code = Code::Delete;
      return true;
    case SpecialKey::Left:
      key.code = Code::Left;
      return true;
    case SpecialKey::Right:
      key.code = Code::Right;
      return true;
    case SpecialKey::Up:
      key.code = Code::Up;
      return true;
    case SpecialKey::Down:
      key.code = Code::Down;
      return true;
    case SpecialKey::Home:
      key.code = Code::Home;
      return true;
    case SpecialKey::End:
      key.code = Code::End;
      return true;
    case SpecialKey::PageUp:
      key.code = Code::PageUp;
      return true;
    case SpecialKey::PageDown:
      key.code = Code::PageDown;
      return true;
    case SpecialKey::None:
      break;
  }
  key.code = Code::Char;
  key.ch = ev.ch;
  // Some keyboards report no character while Ctrl is held: use the letter key.
  if (key.ch == 0 && key.command && ev.keycode >= 0x04 && ev.keycode <= 0x1D) {
    key.ch = static_cast<char>('a' + (ev.keycode - 0x04));
  }
  return key.ch != 0;
}

// ---------------------------------------------------------------------------
// Sleep

bool saveNote();
void showNoSdCard();

[[noreturn]] void enterDeepSleep() {
#if !SOC_PM_SUPPORT_EXT1_WAKEUP
  // Release any hold left from a previous sleep first: a held pad ignores the drive.
  gpio_hold_dis(kBatteryLatch);
  gpio_set_direction(kBatteryLatch, GPIO_MODE_OUTPUT);
  gpio_set_level(kBatteryLatch, 0);
  gpio_hold_en(kBatteryLatch);
#endif
  freeink::PowerManager::powerDownRailsForSleep();
  freeink::PowerManager::deepSleepUntilPowerButton();
}

[[noreturn]] void sleepNow() {
  ESP_LOGI(TAG, "Going to sleep");
  // A failed save cannot be kept: the battery cut clears RAM. It was already
  // reported in the editor footer on the earlier autosave attempts.
  if (page == Page::Editor && editor.dirty()) saveNote();
  if (BleHid.isRunning()) BleHid.end(1000);

  setOrientation(Orientation::Portrait);
  display.clearScreen(0xFF);
  inkdeck::views::drawSleep(*target, screenSize());
  display.displayBuffer(EInkDisplay::HALF_REFRESH);
  display.deepSleep();
  SdMan.shutdown();
  enterDeepSleep();
}

// ---------------------------------------------------------------------------
// Writer

void openNotes() {
  bleStart();
  noteNames = notes::list();
  if (notesSelected > noteNames.size()) notesSelected = noteNames.size();
  setOrientation(kWriterOrientation);
  go(Page::Notes);
}

void startEditor() {
  uint16_t cols = 0;
  uint16_t rows = 0;
  setOrientation(kWriterOrientation);
  inkdeck::views::editorGeometry(screenSize(), cols, rows);
  editor.setGeometry(cols, rows);
  editor.reset();
  editorStatus = nullptr;
  go(Page::Editor);
}

void openSelectedNote() {
  if (notesSelected == 0) {
    openNote = notes::newName();
    noteOnCard = false;
    document.clear();
    startEditor();
    return;
  }
  openNote = noteNames[notesSelected - 1];
  noteOnCard = true;
  const notes::LoadResult result = notes::load(openNote, document);
  if (result != notes::LoadResult::Ok) {
    snprintf(keyboardStatus, sizeof(keyboardStatus), "%s",
             result == notes::LoadResult::TooLarge ? "That note is over 64 KB, too large to open"
                                                   : "Could not read that note");
    needsRender = true;
    return;
  }
  startEditor();
}

bool saveNote() {
  // A new note that was never typed in leaves no empty file behind.
  if (!noteOnCard && document.size() == 0) {
    editor.markSaved();
    return true;
  }
  if (!notes::save(openNote, document)) {
    ESP_LOGE(TAG, "Saving %s failed", openNote.c_str());
    lastEditMs = millis();  // autosave retries after the usual pause, not every loop
    if (editorStatus != kSaveFailed) {
      editorStatus = kSaveFailed;
      needsRender = true;
    }
    return false;
  }
  editor.markSaved();
  noteOnCard = true;
  if (editorStatus == kSaveFailed) {
    editorStatus = nullptr;
    needsRender = true;
  }
  return true;
}

void closeEditor() {
  // Stay in the note if it could not be saved: leaving would drop the text.
  if (editor.dirty() && !saveNote()) return;
  openNotes();
  // Select the note just closed.
  for (size_t i = 0; i < noteNames.size(); ++i) {
    if (noteNames[i] == openNote) notesSelected = i + 1;
  }
}

void editorKey(const inkdeck::Key& key) {
  switch (editor.handle(key)) {
    case inkdeck::EditResult::None:
      return;
    case inkdeck::EditResult::Changed:
      lastEditMs = millis();
      break;
    case inkdeck::EditResult::Full:
      editorStatus = "The note is full (64 KB)";
      break;
    case inkdeck::EditResult::Save:
      saveNote();
      return;
    case inkdeck::EditResult::Close:
      closeEditor();
      return;
    case inkdeck::EditResult::Moved:
    case inkdeck::EditResult::ViewChanged:
      break;
  }
  needsRender = true;
}

// ---------------------------------------------------------------------------
// Keyboard pairing

// One row of the Keyboard page and what selecting it does.
struct KeyboardRow {
  enum class Action { Search, Pair, Forget } action;
  char title[48];
  char detail[48];
  char addr[18];
};

std::vector<KeyboardRow> keyboardRows() {
  std::vector<KeyboardRow> rows;
  KeyboardRow search{KeyboardRow::Action::Search, "Search for keyboards", "", ""};
  snprintf(search.detail, sizeof(search.detail), "%s",
           BleHid.isScanning() ? "Searching..." : "Put the keyboard in pairing mode first");
  rows.push_back(search);
  for (uint8_t i = 0; i < BleHid.deviceCount(); ++i) {
    const freeink::DiscoveredDevice& d = BleHid.device(i);
    if (!d.connectable || !(d.hid || d.hasName)) continue;
    KeyboardRow row{KeyboardRow::Action::Pair, "", "Select to pair", ""};
    snprintf(row.title, sizeof(row.title), "%s", d.name);
    snprintf(row.addr, sizeof(row.addr), "%s", d.addr);
    rows.push_back(row);
  }
  for (uint8_t i = 0; i < BleHid.pairedCount(); ++i) {
    const freeink::PairedHidDevice& p = BleHid.paired(i);
    KeyboardRow row{KeyboardRow::Action::Forget, "", "Paired. Select to forget it", ""};
    snprintf(row.title, sizeof(row.title), "Forget %s", p.name);
    snprintf(row.addr, sizeof(row.addr), "%s", p.addr);
    rows.push_back(row);
  }
  return rows;
}

void openKeyboard() {
  bleStart();
  keyboardSelected = 0;
  keyboardStatus[0] = '\0';
  go(Page::Keyboard);
}

void keyboardSelect() {
  const std::vector<KeyboardRow> rows = keyboardRows();
  if (keyboardSelected >= rows.size()) return;
  const KeyboardRow& row = rows[keyboardSelected];
  switch (row.action) {
    case KeyboardRow::Action::Search:
      BleHid.startScan(10000);
      snprintf(keyboardStatus, sizeof(keyboardStatus), "Searching for 10 seconds...");
      break;
    case KeyboardRow::Action::Pair:
      BleHid.stopScan();
      BleHid.connect(row.addr);
      pairRequested = true;
      snprintf(keyboardStatus, sizeof(keyboardStatus), "Connecting to %s...", row.title);
      break;
    case KeyboardRow::Action::Forget:
      BleHid.forget(row.addr);
      keyboardSelected = 0;
      snprintf(keyboardStatus, sizeof(keyboardStatus), "Forgotten");
      break;
  }
  needsRender = true;
}

// Picks up pairing progress from the Bluetooth task.
void pollKeyboard() {
  if (!BleHid.isRunning()) return;
  BleHid.poll();
  uint32_t passkey = 0;
  if (BleHid.takePairingPasskey(passkey)) {
    snprintf(keyboardStatus, sizeof(keyboardStatus), "Type %06lu on the keyboard, then Enter",
             static_cast<unsigned long>(passkey));
    needsRender = true;
  }
  char reason[40];
  // Background reconnects to a keyboard that is off fail every few seconds:
  // report only the failures of a connect the user asked for.
  if (BleHid.takeConnectFailure(reason, sizeof(reason)) && pairRequested) {
    pairRequested = false;
    snprintf(keyboardStatus, sizeof(keyboardStatus), "Could not connect: %s", reason);
    needsRender = true;
  }
  const bool connected = BleHid.isConnected();
  if (connected != lastConnected) {
    lastConnected = connected;
    if (connected) {
      pairRequested = false;
      BleHid.releaseScanResults();
      snprintf(keyboardStatus, sizeof(keyboardStatus), "Connected to %s", BleHid.connectedName());
    }
    if (page == Page::Editor) editorStatus = connected ? nullptr : "Keyboard disconnected: read only";
    if (page != Page::Timer) needsRender = true;
  }
  if (page == Page::Keyboard && BleHid.deviceCount() != lastDeviceCount) {
    lastDeviceCount = BleHid.deviceCount();
    needsRender = true;
  }
}

// ---------------------------------------------------------------------------
// Switching back to CrossPoint

char slotDescription[48] = "";
bool slotUsable = false;

void openSwitchOs() {
  boot_switch::PassiveSlotInfo info = {};
  slotUsable = boot_switch::peekPassiveSlot(info);
  if (slotUsable) boot_switch::describeSlot(info, slotDescription, sizeof(slotDescription));
  setOrientation(Orientation::Portrait);
  go(Page::SwitchOs);
}

void switchOs() {
  if (!slotUsable) return;
  if (BleHid.isRunning()) BleHid.end(1000);
  setOrientation(Orientation::Portrait);
  display.clearScreen(0xFF);
  inkdeck::views::drawMessage(*target, screenSize(), "Switching...", "Starting CrossPoint.", Hints{{"", "", "", ""}});
  display.displayBuffer(EInkDisplay::HALF_REFRESH);
  if (boot_switch::swapToPassive()) {
    SdMan.shutdown();
    ESP.restart();
  }
  slotUsable = false;
  snprintf(slotDescription, sizeof(slotDescription), "the switch failed");
  needsRender = true;
  cleanRefresh = true;
}

// ---------------------------------------------------------------------------
// Rendering

void render() {
  using namespace inkdeck::views;
  const bool writer = page == Page::Notes || page == Page::Editor;
  setOrientation(writer ? kWriterOrientation : Orientation::Portrait);
  display.clearScreen(0xFF);
  const inkdeck::views::Screen size = screenSize();

  switch (page) {
    case Page::Home: {
      char timerDetail[40] = "Countdown and stopwatch";
      if (timer.state() == inkdeck::Timer::State::Running || timer.state() == inkdeck::Timer::State::Paused) {
        char time[12];
        timer.format(millis(), time, sizeof(time));
        snprintf(timerDetail, sizeof(timerDetail), "%s %s",
                 timer.state() == inkdeck::Timer::State::Running ? "Running" : "Paused", time);
      }
      char keyboardDetail[48] = "Pair a Bluetooth keyboard";
      freeink::PairedHidDevice bond;
      if (BleHid.isConnected()) {
        snprintf(keyboardDetail, sizeof(keyboardDetail), "%s connected", BleHid.connectedName());
      } else if (BleHid.firstSavedBond(bond)) {
        snprintf(keyboardDetail, sizeof(keyboardDetail), "Paired: %s", bond.name);
      }
      const MenuItem items[] = {{"Write", "Markdown notes"},
                                {"Timer", timerDetail},
                                {"Keyboard", keyboardDetail},
                                {"CrossPoint", "Switch to the reader"}};
      char status[32];
      snprintf(status, sizeof(status), "Battery %u%%", batteryPercent());
      drawMenu(*target, size, "InkDeck", status, items, 4, homeSelected, Hints{{"", "Open", "Up", "Down"}});
      break;
    }
    case Page::Timer:
      drawTimer(*target, size, timer, millis());
      timer.format(millis(), lastTimerText, sizeof(lastTimerText));
      break;
    case Page::TimerDone:
      drawTimerFinished(*target, size, timer);
      break;
    case Page::Notes: {
      std::vector<const char*> names;
      names.reserve(noteNames.size());
      for (const std::string& n : noteNames) names.push_back(n.c_str());
      char footer[96];
      if (keyboardStatus[0] != '\0') {
        snprintf(footer, sizeof(footer), "%s", keyboardStatus);
        keyboardStatus[0] = '\0';  // shown once
      } else if (BleHid.isConnected()) {
        snprintf(footer, sizeof(footer), "Enter open  -  Esc home  -  Keyboard: %s", BleHid.connectedName());
      } else {
        snprintf(footer, sizeof(footer), "No keyboard connected: notes open read only");
      }
      drawNoteList(*target, size, names.data(), names.size(), notesSelected, footer);
      break;
    }
    case Page::Editor: {
      const char* status = editorStatus;
      if (status == nullptr && !BleHid.isConnected()) status = "No keyboard: read only. Back closes the note";
      drawEditor(*target, size, editor, EditorChrome{openNote.c_str(), status});
      break;
    }
    case Page::Keyboard: {
      const std::vector<KeyboardRow> rows = keyboardRows();
      std::vector<MenuItem> items;
      items.reserve(rows.size());
      for (const KeyboardRow& r : rows) items.push_back(MenuItem{r.title, r.detail});
      if (keyboardSelected >= items.size()) keyboardSelected = items.size() - 1;
      char status[64];
      if (keyboardStatus[0] != '\0') {
        snprintf(status, sizeof(status), "%s", keyboardStatus);
      } else if (BleHid.isConnected()) {
        snprintf(status, sizeof(status), "Connected: %s", BleHid.connectedName());
      } else {
        snprintf(status, sizeof(status), "No keyboard connected");
      }
      drawMenu(*target, size, "Keyboard", status, items.data(), items.size(), keyboardSelected,
               Hints{{"Back", "Select", "Up", "Down"}});
      break;
    }
    case Page::SwitchOs: {
      char body[200];
      if (slotUsable) {
        snprintf(body, sizeof(body),
                 "The other slot holds %s.\n\nInkDeck stays installed. To come back, use Switch OS in "
                 "CrossPoint's settings, or hold Up while turning it on.",
                 slotDescription);
      } else {
        snprintf(body, sizeof(body), "No firmware found in the other slot (%s). Flash CrossPoint first.",
                 slotDescription[0] ? slotDescription : "empty");
      }
      drawMessage(*target, size, slotUsable ? "Switch to CrossPoint?" : "Can't switch", body,
                  Hints{{"Back", slotUsable ? "Switch" : "", "", ""}});
      break;
    }
  }

  // The periodic half refresh blocks far longer than a fast one, and keys
  // typed meanwhile can overflow the keyboard queue: hold it for a pause.
  const bool typing = page == Page::Editor && millis() - lastKeyMs < 1500;
  ++fastRefreshes;
  const bool clean = cleanRefresh || (fastRefreshes >= kFastRefreshesPerClean && !typing);
  display.displayBuffer(clean ? EInkDisplay::HALF_REFRESH : EInkDisplay::FAST_REFRESH);
  if (clean) fastRefreshes = 0;
  cleanRefresh = false;
  needsRender = false;
}

// ---------------------------------------------------------------------------
// Input

// List navigation shared by the menus: Up/Left back, Down/Right forward.
void moveSelection(size_t& selected, const size_t count, const int delta) {
  if (count == 0 || delta == 0) return;
  if (delta < 0) selected = selected == 0 ? count - 1 : selected - 1;
  if (delta > 0) selected = selected + 1 >= count ? 0 : selected + 1;
  needsRender = true;
}

int navDelta() {
  if (input.wasPressed(InputManager::BTN_UP) || input.wasPressed(InputManager::BTN_LEFT)) return -1;
  if (input.wasPressed(InputManager::BTN_DOWN) || input.wasPressed(InputManager::BTN_RIGHT)) return 1;
  return 0;
}

void handleButtons() {
  const bool confirm = input.wasPressed(InputManager::BTN_CONFIRM);
  const bool back = input.wasPressed(InputManager::BTN_BACK);
  switch (page) {
    case Page::Home:
      moveSelection(homeSelected, 4, navDelta());
      if (!confirm) break;
      switch (homeSelected) {
        case 0:
          openNotes();
          break;
        case 1:
          go(Page::Timer);
          break;
        case 2:
          openKeyboard();
          break;
        default:
          openSwitchOs();
          break;
      }
      break;
    case Page::Timer: {
      const unsigned long now = millis();
      if (confirm) {
        timer.startPause(now);
        needsRender = true;
      } else if (back) {
        if (timer.state() == inkdeck::Timer::State::Idle) {
          go(Page::Home);
        } else {
          timer.reset();
          needsRender = true;
        }
      } else if (input.wasPressed(InputManager::BTN_LEFT) || input.wasPressed(InputManager::BTN_RIGHT)) {
        timer.stepMinutes(input.wasPressed(InputManager::BTN_LEFT) ? -1 : 1);
        needsRender = true;
      } else if (input.wasPressed(InputManager::BTN_UP) || input.wasPressed(InputManager::BTN_DOWN)) {
        timer.toggleMode();
        needsRender = true;
      }
      break;
    }
    case Page::TimerDone:
      if (input.wasAnyPressed()) {
        timer.reset();
        go(timerReturn);
      }
      break;
    case Page::Notes:
      moveSelection(notesSelected, noteNames.size() + 1, navDelta());
      if (confirm) openSelectedNote();
      if (back) go(Page::Home);
      break;
    case Page::Editor:
      if (back) closeEditor();
      if (input.wasPressed(InputManager::BTN_UP)) editorKey(inkdeck::Key{inkdeck::Key::Code::PageUp, 0, false});
      if (input.wasPressed(InputManager::BTN_DOWN)) editorKey(inkdeck::Key{inkdeck::Key::Code::PageDown, 0, false});
      break;
    case Page::Keyboard:
      if (const int delta = navDelta()) moveSelection(keyboardSelected, keyboardRows().size(), delta);
      if (confirm) keyboardSelect();
      if (back) {
        if (BleHid.isScanning()) BleHid.stopScan();
        go(Page::Home);
      }
      break;
    case Page::SwitchOs:
      if (confirm && slotUsable) switchOs();
      if (back) {
        if (sdOk) {
          go(Page::Home);
        } else {
          showNoSdCard();
        }
      }
      break;
  }
}

void handleKeys() {
  freeink::KeyEvent ev;
  while (BleHid.popKey(ev)) {
    lastActivityMs = millis();
    lastKeyMs = lastActivityMs;
    if (page == Page::TimerDone) {
      timer.reset();
      go(timerReturn);
      continue;
    }
    inkdeck::Key key;
    if (!translate(ev, key)) continue;
    using Code = inkdeck::Key::Code;
    switch (page) {
      case Page::Editor:
        editorKey(key);
        break;
      case Page::Notes:
        if (key.code == Code::Up) moveSelection(notesSelected, noteNames.size() + 1, -1);
        if (key.code == Code::Down) moveSelection(notesSelected, noteNames.size() + 1, 1);
        if (key.code == Code::Enter) openSelectedNote();
        if (key.code == Code::Escape) go(Page::Home);
        if (key.code == Code::Char && key.command && (key.ch | 0x20) == 'n') {
          notesSelected = 0;
          openSelectedNote();
        }
        break;
      default:
        break;  // the other screens are button-driven
    }
    if (page != Page::Editor && page != Page::Notes) break;
  }
}

void tickTimer() {
  const unsigned long now = millis();
  if (timer.tick(now)) {
    if (page == Page::Editor && editor.dirty()) saveNote();
    timerReturn = page == Page::TimerDone ? Page::Timer : page;
    if (timerReturn == Page::Keyboard || timerReturn == Page::SwitchOs) timerReturn = Page::Timer;
    go(Page::TimerDone);
    return;
  }
  if (page == Page::Timer && timer.state() == inkdeck::Timer::State::Running) {
    char text[12];
    timer.format(now, text, sizeof(text));
    if (strcmp(text, lastTimerText) != 0) needsRender = true;
  }
}

// ---------------------------------------------------------------------------
// Boot

void showNoSdCard() {
  ESP_LOGE(TAG, "SD card failed");
  page = Page::Home;  // not rendered: the loop only waits for Power without a card
  setOrientation(Orientation::Portrait);
  display.clearScreen(0xFF);
  inkdeck::views::drawMessage(*target, screenSize(), "No SD card",
                              "Insert a FAT32 card, then press Power twice. Notes are kept in /InkDeck on the "
                              "card.\n\nHold Up while pressing Power to switch to CrossPoint.",
                              Hints{{"", "", "", ""}});
  display.displayBuffer(EInkDisplay::HALF_REFRESH);
  needsRender = false;
}

// A smaller copy of CrossPoint's HalGPIO::getWakeupReason (lib/hal/HalGPIO.cpp):
// keep the two in step.
enum class Wake { PowerButton, UsbPlugged, Other };

Wake wakeReason() {
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  const esp_reset_reason_t reset = esp_reset_reason();
  if (reset == ESP_RST_DEEPSLEEP && (cause == ESP_SLEEP_WAKEUP_GPIO || cause == ESP_SLEEP_WAKEUP_EXT1)) {
    return Wake::PowerButton;
  }
  if (cause == ESP_SLEEP_WAKEUP_UNDEFINED && reset == ESP_RST_POWERON) {
    return usbConnected() ? Wake::UsbPlugged : Wake::PowerButton;
  }
  return Wake::Other;  // flashed, restarted, or switched to from CrossPoint
}

void settleInput(const unsigned long ms) {
  const unsigned long start = millis();
  while (millis() - start < ms) {
    input.update();
    delay(10);
  }
}

}  // namespace

void setup() {
  // Some X4 revisions only stay on while Power is held until this latches them.
  BoardConfig::holdPowerRails();
  isX3 = freeink::selectXteinkDevice();
  if (!isX3) freeink::applyXteinkDisplayController();
  const BoardConfig::BoardProfile& board = BoardConfig::ACTIVE;
  SPI.begin(board.display.sclk, board.sd.miso, board.display.mosi, board.display.cs);
  if (!isX3) {
    pinMode(board.batteryAdc, INPUT);
    pinMode(board.usbDetect, INPUT);
  }
  if (board.usbDetect >= 0 && !board.usbDetectActiveHigh) pinMode(board.usbDetect, INPUT_PULLUP);
  input.begin();

  const Wake wake = wakeReason();
  bool switchChord = false;
  if (wake == Wake::UsbPlugged) enterDeepSleep();  // the cable powered the board up: back to sleep
  if (wake == Wake::PowerButton) {
    // Same chord as CrossPoint: hold Up while pressing Power to switch OS.
    settleInput(500);
    switchChord = input.isPressed(InputManager::BTN_UP);
  }

  // SD first: on the X3 its power switch also frees the display bus lines,
  // which an unpowered card holds down after sleep.
  sdOk = SdMan.begin();
  if (!sdOk) BoardConfig::releaseSdRail();

  if (isX3) display.setDisplayX3();
  display.begin();
  static freeink::ui::DisplayTarget targetInstance(display.getFrameBuffer(), display.getDisplayWidth(),
                                                   display.getDisplayHeight(), display.getDisplayWidthBytes(),
                                                   Orientation::Portrait);
  target = &targetInstance;
  inkdeck::views::installFonts(*target);

  ESP_LOGI(TAG, "InkDeck " INKDECK_VERSION " on %s", isX3 ? "X3" : "X4");
  if (switchChord) {
    openSwitchOs();
  } else if (!sdOk) {
    showNoSdCard();
  } else {
    go(Page::Home);
  }

  // Leave setup with Power released, or its release would read as "sleep".
  freeink::PowerManager::waitForPowerButtonRelease();
  settleInput(50);
  lastActivityMs = millis();
}

void loop() {
  input.update();
  if (input.wasAnyPressed()) lastActivityMs = millis();
  if (input.wasReleased(InputManager::BTN_POWER)) sleepNow();
  if (!sdOk && page != Page::SwitchOs) {
    // Only the "No SD card" message, Power and the idle sleep work without a card.
    if (millis() - lastActivityMs >= kIdleSleepMs) sleepNow();
    delay(10);
    return;
  }
  pollKeyboard();

  handleButtons();
  handleKeys();
  tickTimer();

  if (page == Page::Editor && editor.dirty() && millis() - lastEditMs >= kAutosaveMs) saveNote();

  const bool timerActive = timer.state() == inkdeck::Timer::State::Running;
  if (!timerActive && millis() - lastActivityMs >= kIdleSleepMs) sleepNow();

  if (needsRender) render();
  delay(10);
}
