#include "DualOs.h"

#include <Arduino.h>
#include <BoardConfig.h>
#include <BootSwitch.h>
#include <PowerManager.h>
#include <SDCardManager.h>
#include <XteinkDetect.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <esp_system.h>

#include <cstdio>

namespace dualos {
namespace {

// Driving GPIO13 low cuts battery power on the X3/X4, so sleep ends in a cold
// boot (as in CrossPoint's lib/hal/HalPowerManager.cpp).
constexpr gpio_num_t kBatteryLatch = GPIO_NUM_13;

// How long the button levels get to settle before the chord is read.
constexpr unsigned long kChordSettleMs = 500;

enum class Slot { Unusable, Usable, Switching };
Slot slot = Slot::Unusable;
char slotMessage[160] = "";

bool usbConnected(const bool isX3) {
  // The X3 uses GPIO20 for I2C, so only the X4 can see USB this way.
  const auto& board = BoardConfig::ACTIVE;
  if (isX3 || board.usbDetect < 0) return false;
  pinMode(board.usbDetect, board.usbDetectActiveHigh ? INPUT : INPUT_PULLUP);
  return digitalRead(board.usbDetect) == (board.usbDetectActiveHigh ? HIGH : LOW);
}

// A smaller copy of CrossPoint's HalGPIO::getWakeupReason (lib/hal/HalGPIO.cpp):
// keep the two in step.
enum class Wake { PowerButton, UsbPlugged, Other };

Wake wakeReason(const bool isX3) {
  const esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  const esp_reset_reason_t reset = esp_reset_reason();
  if (reset == ESP_RST_DEEPSLEEP && cause == ESP_SLEEP_WAKEUP_GPIO) return Wake::PowerButton;
  if (cause == ESP_SLEEP_WAKEUP_UNDEFINED && reset == ESP_RST_POWERON) {
    return usbConnected(isX3) ? Wake::UsbPlugged : Wake::PowerButton;
  }
  return Wake::Other;  // flashed, restarted, or switched to from CrossPoint
}

}  // namespace

void latchPower() { BoardConfig::holdPowerRails(); }

bool begin(InputManager& input, const bool isX3) {
  // Newer X4 panels carry a different display controller.
  if (!isX3) freeink::applyXteinkDisplayController();
  input.begin();

  const Wake wake = wakeReason(isX3);
  if (wake == Wake::UsbPlugged) powerOff();
  if (wake != Wake::PowerButton) return false;

  const unsigned long start = millis();
  while (millis() - start < kChordSettleMs) {
    input.update();
    delay(10);
  }
  return input.isPressed(InputManager::BTN_UP);
}

void inspectSlot() {
  boot_switch::PassiveSlotInfo info = {};
  slot = boot_switch::peekPassiveSlot(info) ? Slot::Usable : Slot::Unusable;
  if (slot == Slot::Unusable) {
    snprintf(slotMessage, sizeof(slotMessage), "No firmware found in the other slot.\nFlash CrossPoint first.");
    return;
  }
  char description[48];
  boot_switch::describeSlot(info, description, sizeof(description));
  snprintf(slotMessage, sizeof(slotMessage),
           "Other slot: %s\n\nTo come back, hold Up while\nturning on, or use Switch OS\nin CrossPoint's settings.",
           description);
}

bool canSwitch() { return slot == Slot::Usable; }

const char* title() {
  switch (slot) {
    case Slot::Usable:
      return "Switch to CrossPoint?";
    case Slot::Switching:
      return "Switching";
    case Slot::Unusable:
      break;
  }
  return "Can't switch";
}

const char* message() { return slotMessage; }

bool switchSlot() {
  if (!canSwitch() || !boot_switch::swapToPassive()) return false;
  slot = Slot::Switching;
  snprintf(slotMessage, sizeof(slotMessage), "Starting CrossPoint...");
  return true;
}

void powerOff() {
  // Release any hold left from a previous sleep first: a held pad ignores the drive.
  gpio_hold_dis(kBatteryLatch);
  gpio_set_direction(kBatteryLatch, GPIO_MODE_OUTPUT);
  gpio_set_level(kBatteryLatch, 0);
  gpio_hold_en(kBatteryLatch);
  freeink::PowerManager::powerDownRailsForSleep();
  freeink::PowerManager::deepSleepUntilPowerButton();
}

}  // namespace dualos
