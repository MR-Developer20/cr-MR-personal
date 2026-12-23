#pragma once

#include <TodoList.h>

#include <cstdint>
#include <vector>

// One BLE sync of the to-do list with the phone app, run on its own task. The device is the
// GATT client: it finds the phone advertising the to-do service, sends the items toggled or
// written on the device, then reads the phone's list. docs/todo-ble-sync.md describes the protocol.
//
// bleturner owns the radio in a book and, for the keyboard, on the to-do screen. A sync runs only
// from the to-do screen, which stops that radio first (bleturner::stopNow); start() refuses while it is up.
namespace todosync {

enum class State : uint8_t { Idle, Searching, Exchanging, Done, Failed };

enum class Failure : uint8_t {
  None,
  Unsupported,  // built without BLE
  RadioBusy,    // the page turner's or keyboard's radio is still up
  LowMemory,
  RadioStart,
  NotFound,  // no phone advertised the service
  Connect,
  Protocol,  // the phone's service or data was not usable
  Cancelled,
};

// Starts a sync of items: their device changes are copied now, so items may be read but must
// not be replaced until the sync ends. False (with failure() set) when it cannot start.
bool start(const std::vector<todo::Item>& items);
// Main loop. A Done sync hands over the phone's list once; the caller adopts it.
State state();
Failure failure();
struct Result {
  std::vector<todo::Item> items;
  bool truncated = false;
  // The phone took the items and texts written on the device; older apps cannot.
  bool editsSent = false;
};
bool takeResult(Result& out);
// Cancels a sync and waits up to timeoutMs for the radio to stop, including a stack an earlier
// sync left up because its link would not close. False: still stopping.
bool stop(uint32_t timeoutMs);
// A sync's task still runs (the radio may be up).
bool active();
// The Bluetooth stack is the sync's: its task runs, or it left the stack up for a link that
// would not close. Nothing else may start or tear down the stack meanwhile.
bool holdsStack();

}  // namespace todosync
