#pragma once

// What this repository adds to the Free-Ink InkDeck firmware: the switch to
// CrossPoint in the other app slot, and the X4/X3 power handling the switch
// chord depends on. ../patches/dual-os.patch hooks these into the upstream code.

#include <InputManager.h>

namespace dualos {

// First thing in setup(): keeps the board powered after Power is released.
void latchPower();

// Right after board detection. Picks the driver for newer X4 panels, starts `input` and returns true when Up was held
// while pressing Power, the same chord as in CrossPoint. If only a USB cable
// powered the board up, goes back to sleep instead of returning.
bool begin(InputManager& input, bool isX3);

// Looks at the other app slot, for message() and canSwitch().
void inspectSlot();
bool canSwitch();
const char* title();
const char* message();

// Makes the bootloader start the other slot. On success title() and message()
// say so, and the caller shows them and restarts.
bool switchSlot();

// Cuts battery power like CrossPoint does; Power then cold-boots the device.
[[noreturn]] void powerOff();

}  // namespace dualos
