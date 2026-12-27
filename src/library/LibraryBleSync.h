#pragma once

#include <cstddef>
#include <cstdint>

// One Bluetooth transfer of publication files from the companion app to /jwpub/E and
// /jwpub/S, run on its own task. The device is the GATT client: it finds the phone
// advertising the library service, reads its manifest and pulls every file the card does not
// have. docs/library-ble-transfer.md describes the protocol.
//
// Like the to-do sync it needs the radio and the memory to itself: start() refuses while the
// page turner, the keyboard or a to-do sync has the stack.
namespace librarysync {

enum class State : uint8_t { Idle, Searching, Receiving, Done, Failed };

enum class Failure : uint8_t {
  None,
  Unsupported,  // built without BLE
  RadioBusy,
  LowMemory,
  RadioStart,
  NotFound,  // no phone advertised the service
  Connect,
  Protocol,  // the phone's service or data was not usable
  Card,      // the file could not be written
  Damaged,   // a received file failed its checksum
  Cancelled,
};

struct Progress {
  uint32_t receivedBytes = 0;  // of the current file
  uint32_t totalBytes = 0;     // of the current file
  uint8_t file = 0;            // 1-based number of the current file
  uint8_t files = 0;           // files this transfer will receive
};

bool start();
State state();
Failure failure();
Progress progress();
// Files written by the transfer that ran last.
uint8_t receivedFiles();
// Back to Idle once the screen has shown a finished transfer.
void acknowledge();
// Cancels and waits up to timeoutMs for the radio to stop. False: still stopping.
bool stop(uint32_t timeoutMs);
bool active();
// The Bluetooth stack is the transfer's; nothing else may start or tear it down.
bool holdsStack();

}  // namespace librarysync
