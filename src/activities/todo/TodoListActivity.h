#pragma once

#include <vector>

#include "activities/UiListActivity.h"
#include "todo/TodoBleSync.h"

// The to-do list, checked off with Confirm or a tap. A short power click syncs it with the phone
// app over BLE; the sync status is a heading above the first item. Items are added, edited and
// removed in the app.
class TodoListActivity final : public UiListActivity {
 public:
  TodoListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  // The radio needs full speed and must not be left up by auto sleep.
  bool skipLoopDelay() override { return todosync::active(); }
  bool preventAutoSleep() override { return todosync::active(); }

 private:
  int listCount() const override { return static_cast<int>(rowItems.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  void onBackButton() override;
  const char* headerTitle() const override;

  void rebuildRows();
  void startSync();
  // Applies a finished sync: true when the list changed.
  bool takeSyncResult();
  const char* syncStatusText() const;

  // Row i is item i. Labels point into TODO_STORE items.
  std::vector<freeink::ui::ListItem> rowItems;
  todosync::State shownState = todosync::State::Idle;
  // A sync started here is still running or not yet shown.
  bool watchingSync = false;
  bool lastSyncTruncated = false;
};
