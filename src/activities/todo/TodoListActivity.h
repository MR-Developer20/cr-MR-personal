#pragma once

#include <TodoEditor.h>

#include <string>
#include <string_view>
#include <vector>

#include "activities/UiListActivity.h"
#include "todo/TodoBleSync.h"

// The to-do list. Confirm or a tap checks an item off, holding Confirm edits it, and a short power
// click syncs the list with the phone app over BLE; the status is a heading above the first item.
//
// With the Bluetooth keyboard chosen in Settings connected, the screen turns to landscape with the
// front buttons on the right, and items are written and edited in place (lib/TodoList TodoEditor).
// The keyboard and the sync share one radio: a sync disconnects the keyboard until it ends.
class TodoListActivity final : public UiListActivity {
 public:
  TodoListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  // The radio needs full speed and must not be left up by auto sleep.
  bool skipLoopDelay() override { return todosync::active(); }
  bool preventAutoSleep() override;
  bool wantsKeyboard() const override;

 private:
  enum class KeyboardState : uint8_t { Off, StartFailed, Linked };

  int listCount() const override { return static_cast<int>(rowItems.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  bool handleButtons() override;
  void navigateButtons() override;
  void onRowLongPress(int index) override;
  void onBackButton() override;
  const char* headerTitle() const override;
  void drawChrome() override;
  void drawFooter() override;

  // Fills the rows from the list and the text being typed. Caller holds the render lock.
  void fillRows();
  void rebuildRows();
  const char* statusText() const;
  const char* syncStatusText() const;

  // A sync was asked for, runs, or has a result this screen has not taken yet: the list must not
  // change and the radio is the sync's.
  bool syncBusy() const { return syncAsked || watchingSync || todosync::active(); }
  void askSync();
  void stepSync();
  // Applies a finished sync: true when the list changed.
  bool takeSyncResult();

  void stepKeyboard();
  void setLandscape(bool on);
  // False when the key left the screen.
  bool handleKey(todo::Key key, char ch);
  void beginEdit();
  // Puts the typed text into the list. Caller holds the render lock and saves the list.
  void storeText(std::string_view text);
  // Stores what is being typed and ends the typing. Caller holds the render lock. True when the
  // list changed and has to be saved.
  bool finishTyping();
  void saveList();
  void openOnScreenKeyboard();
  // With the Bluetooth keyboard when it is connected, else the on-screen one.
  void editSelected();

  // Row i is item i, plus a last row while a new item is typed. Labels point into TODO_STORE
  // items or typedLabel.
  std::vector<freeink::ui::ListItem> rowItems;
  std::string typedLabel;
  todo::Editor editor;
  // The item being edited, while editor is in EditItem.
  size_t editIndex = 0;
  bool listFull = false;
  // The last save failed: the file is behind the list.
  bool unsaved = false;

  KeyboardState shownKeyboard = KeyboardState::Off;
  bool landscape = false;
  uint32_t lastLinkedMs = 0;
  uint32_t lastKeyMs = 0;

  todosync::State shownState = todosync::State::Idle;
  bool syncAsked = false;
  uint32_t syncAskedMs = 0;
  // A sync started here is still running or not yet shown.
  bool watchingSync = false;
  bool lastSyncTruncated = false;
  bool lastSyncKeptEdits = false;
};
