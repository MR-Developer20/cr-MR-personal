#include "TodoListActivity.h"

#include <BlePageTurner.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <esp_random.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "TodoStore.h"
#include "activities/ActivityManager.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
// How long leaving the screen waits for a sync's radio to stop. ActivityManager already waits for
// it before a screen change; this only covers sleep, which skips that wait.
constexpr uint32_t STOP_TIMEOUT_MS = 5000;
// How long a sync waits for the keyboard's radio to stop before it reports Bluetooth as busy.
constexpr uint32_t RADIO_HANDOVER_MS = 10000;
// The screen stays in landscape this long without the keyboard, so a short drop or a sync does not
// turn it twice.
constexpr uint32_t LANDSCAPE_GRACE_MS = 15000;
// Typing counts as activity for auto sleep.
constexpr uint32_t KEY_ACTIVITY_MS = 1000;
constexpr unsigned long EDIT_HOLD_MS = 700;
// Room for the longest text in portrait while it is typed.
constexpr uint8_t TYPING_MAX_LINES = 4;

// Long items wrap onto a second line, which ends in an ellipsis. The checkbox is narrow, so the
// text runs up to it instead of being balanced against it.
void wrapItemLabels(fui::ListProps& props, const fui::TextStyle& body) {
  props.labelText = body;
  props.labelText.maxLines = 2;
  props.balanceWrappedLabelWithValue = false;
}
}  // namespace

TodoListActivity::TodoListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("TodoList", renderer, mappedInput, /*wantsTouchLongPress=*/true) {}

void TodoListActivity::onEnter() {
  UiListActivity::onEnter();
  TODO_STORE.loadFromFile();
  shownState = todosync::State::Idle;
  syncAsked = false;
  watchingSync = false;
  lastSyncTruncated = false;
  lastSyncKeptEdits = false;
  rebuildRows();
  nav.selected = 0;
}

// Runs with the render lock held (ActivityManager::exitActivity).
void TodoListActivity::onExit() {
  if (!todosync::stop(STOP_TIMEOUT_MS)) LOG_ERR("TODO", "Sync still stopping on exit");
  // A sync this visit started that finished but was not shown yet still updates the list.
  if (watchingSync && takeSyncResult()) unsaved = true;
  // Sleep and Home must not lose a half-typed item; only Escape and Back drop it.
  if (finishTyping()) unsaved = true;
  // Also retries a save that failed for memory while the radio was up.
  if (unsaved) saveList();
  if (landscape) renderer.setOrientation(GfxRenderer::Portrait);
  landscape = false;
  std::vector<fui::ListItem>().swap(rowItems);
  TODO_STORE.release();
  UiListActivity::onExit();
}

void TodoListActivity::rebuildRows() {
  RenderLock lock(*this);
  fillRows();
}

void TodoListActivity::fillRows() {
  const auto& items = TODO_STORE.getItems();
  rowItems.clear();
  rowItems.reserve(items.size() + 1);
  if (editor.editing()) typedLabel = editor.display();

  for (size_t i = 0; i < items.size(); ++i) {
    fui::ListItem row;
    const bool edited = editor.mode() == todo::Editor::Mode::EditItem && i == editIndex;
    row.label = edited ? typedLabel.c_str() : items[i].text.c_str();
    row.toggle = true;
    row.toggleChecked = items[i].done;
    row.actionValue = static_cast<int16_t>(i);
    rowItems.push_back(row);
  }
  if (editor.mode() == todo::Editor::Mode::NewItem) {
    fui::ListItem row;
    row.label = typedLabel.c_str();
    row.toggle = true;
    row.actionValue = static_cast<int16_t>(items.size());
    rowItems.push_back(row);
  }
  // The heading follows the typed row, which may be a screen away from the first.
  size_t headingRow = 0;
  if (editor.mode() == todo::Editor::Mode::NewItem) headingRow = rowItems.size() - 1;
  if (editor.mode() == todo::Editor::Mode::EditItem) headingRow = editIndex;
  if (headingRow < rowItems.size()) rowItems[headingRow].sectionHeading = statusText();
}

const char* TodoListActivity::statusText() const {
  switch (editor.mode()) {
    case todo::Editor::Mode::NewItem:
      return tr(STR_TODO_NEW_HINT);
    case todo::Editor::Mode::EditItem:
      return tr(STR_TODO_EDIT_HINT);
    case todo::Editor::Mode::Browse:
      break;
  }
  if (listFull) return tr(STR_TODO_FULL);
  if (shownState != todosync::State::Idle) return syncStatusText();
  switch (shownKeyboard) {
    case KeyboardState::Linked:
      return tr(STR_TODO_KEYBOARD_HINT);
    case KeyboardState::StartFailed:
      return tr(STR_BT_START_FAILED);
    case KeyboardState::Off:
      break;
  }
  return syncStatusText();
}

const char* TodoListActivity::syncStatusText() const {
  switch (shownState) {
    case todosync::State::Searching:
      return tr(STR_TODO_SEARCHING);
    case todosync::State::Exchanging:
      return tr(STR_TODO_SYNCING);
    case todosync::State::Done:
      if (lastSyncKeptEdits) return tr(STR_TODO_SYNCED_EDITS_KEPT);
      return lastSyncTruncated ? tr(STR_TODO_SYNCED_TRUNCATED) : tr(STR_TODO_SYNCED);
    case todosync::State::Failed:
      switch (todosync::failure()) {
        case todosync::Failure::Unsupported:
          return tr(STR_TODO_UNSUPPORTED);
        case todosync::Failure::RadioBusy:
          return tr(STR_TODO_RADIO_BUSY);
        case todosync::Failure::LowMemory:
          return tr(STR_TODO_LOW_MEMORY);
        case todosync::Failure::NotFound:
          return tr(STR_TODO_NOT_FOUND);
        default:
          return tr(STR_TODO_SYNC_FAILED);
      }
    case todosync::State::Idle:
      break;
  }
  return tr(STR_TODO_SYNC_HINT);
}

void TodoListActivity::askSync() {
  // A sync that just ended still has its result waiting for loop().
  if (syncBusy()) return;
  bool changed;
  {
    RenderLock lock(*this);
    changed = finishTyping();
    listFull = false;
    syncAsked = true;
    syncAskedMs = millis();
    shownState = todosync::State::Searching;
    fillRows();
  }
  if (changed) saveList();
  // The status heading sits above the first item.
  if (!rowItems.empty()) moveSelectionTo(0);
}

// Caller holds the render lock or is the only one touching the rows: their labels point
// into the items being replaced.
bool TodoListActivity::takeSyncResult() {
  todosync::Result result;
  if (!todosync::takeResult(result)) return false;
  auto& items = TODO_STORE.getItems();
  const bool allKept = todo::adoptSnapshot(items, std::move(result.items), result.editsSent);
  lastSyncTruncated = result.truncated || !allKept;
  lastSyncKeptEdits = todo::hasLocalEdits(items);
  return true;
}

void TodoListActivity::stepSync() {
  if (syncAsked) {
    // The keyboard's radio stops first; a radio that does not is reported by start().
    if (!bleturner::stopNow(0) && millis() - syncAskedMs < RADIO_HANDOVER_MS) return;
    syncAsked = false;
    watchingSync = todosync::start(TODO_STORE.getItems());
    if (!watchingSync) {
      shownState = todosync::State::Failed;
      rebuildRows();
      requestUpdate();
    }
    return;
  }
  if (!watchingSync) return;

  const todosync::State state = todosync::state();
  const bool ended = state == todosync::State::Done || state == todosync::State::Failed;
  if (!ended && state == shownState) return;
  bool changed = false;
  {
    RenderLock lock(*this);
    if (ended) watchingSync = false;
    if (state == todosync::State::Done) changed = takeSyncResult();
    shownState = state;
    fillRows();
  }
  if (changed) {
    saveList();
    LOG_INF("TODO", "Synced %zu items", TODO_STORE.getItems().size());
  }
  // Show the status heading above the first item; the list may have been scrolled meanwhile.
  moveSelectionTo(0);
}

// Whether there is a keyboard to use is bleturner's to decide.
bool TodoListActivity::wantsKeyboard() const { return !syncBusy(); }

bool TodoListActivity::preventAutoSleep() {
  return syncBusy() || (lastKeyMs != 0 && millis() - lastKeyMs < KEY_ACTIVITY_MS);
}

void TodoListActivity::stepKeyboard() {
  const bool linked = wantsKeyboard() && bleturner::keyboardLinked();
  const uint32_t now = millis();
  if (linked || (landscape && syncBusy())) lastLinkedMs = now;
  setLandscape(linked || (landscape && now - lastLinkedMs < LANDSCAPE_GRACE_MS));

  const KeyboardState state = linked                                                  ? KeyboardState::Linked
                              : wantsKeyboard() && bleturner::status().readerDeferred ? KeyboardState::StartFailed
                                                                                      : KeyboardState::Off;
  if (state != shownKeyboard) {
    shownKeyboard = state;
    rebuildRows();
    requestUpdate();
  }
  if (!linked) return;

  bleturner::TypedKey typed;
  while (!syncBusy() && bleturner::pollKey(typed)) {
    lastKeyMs = now;
    const todo::Key key = todo::keyFor(typed.usage, typed.mods, typed.ch);
    if (key != todo::Key::None && !handleKey(key, typed.ch)) return;
  }
}

void TodoListActivity::setLandscape(const bool on) {
  if (on == landscape) return;
  {
    RenderLock lock(*this);
    landscape = on;
    // The X4's front buttons are then on the right.
    renderer.setOrientation(on ? GfxRenderer::LandscapeCounterClockwise : GfxRenderer::Portrait);
  }
  moveSelectionTo(nav.selected);
}

bool TodoListActivity::handleKey(const todo::Key key, const char ch) {
  using Action = todo::Editor::Action;
  const bool hadNote = listFull || (!editor.editing() && shownState != todosync::State::Idle);
  listFull = false;
  // Any key ends the note of the last sync, so the heading can say what the keys do.
  if (!syncBusy()) shownState = todosync::State::Idle;

  switch (editor.handle(key, ch, TODO_STORE.getItems().size() < todo::MAX_ITEMS)) {
    case Action::None:
      if (hadNote) {
        rebuildRows();
        requestUpdate();
      }
      return true;
    case Action::Redraw:
      rebuildRows();
      // Dropping the only new item leaves an empty list.
      moveSelectionTo(editor.mode() == todo::Editor::Mode::NewItem
                          ? listCount() - 1
                          : std::max(0, std::min(nav.selected.load(), listCount() - 1)));
      return true;
    case Action::ListFull:
      listFull = true;
      rebuildRows();
      moveSelectionTo(0);
      return true;
    case Action::Toggle:
      if (nav.selected < listCount()) activateIndex(nav.selected);
      return true;
    case Action::EditSelected:
      beginEdit();
      return true;
    case Action::SelectPrevious:
      moveSelectionTo(ButtonNavigator::previousIndex(nav.selected, listCount()));
      return true;
    case Action::SelectNext:
      moveSelectionTo(ButtonNavigator::nextIndex(nav.selected, listCount()));
      return true;
    case Action::PagePrevious:
      moveSelectionTo(ButtonNavigator::previousPageIndex(nav.selected, listCount(), nav.inputPageRows()));
      return true;
    case Action::PageNext:
      moveSelectionTo(ButtonNavigator::nextPageIndex(nav.selected, listCount(), nav.inputPageRows()));
      return true;
    case Action::Save: {
      const bool newItem = editor.mode() == todo::Editor::Mode::NewItem;
      {
        RenderLock lock(*this);
        storeText(editor.text());
        if (newItem && TODO_STORE.getItems().size() < todo::MAX_ITEMS) {
          editor.beginNew();
        } else {
          editor.close();
        }
        fillRows();
      }
      saveList();
      moveSelectionTo(newItem ? listCount() - 1 : static_cast<int>(editIndex));
      return true;
    }
    case Action::Leave:
      onBackButton();
      return false;
  }
  return true;
}

void TodoListActivity::beginEdit() {
  const auto& items = TODO_STORE.getItems();
  const int selected = nav.selected;
  if (selected < 0 || selected >= static_cast<int>(items.size())) return;
  editIndex = static_cast<size_t>(selected);
  editor.beginEdit(items[editIndex].text);
  rebuildRows();
  moveSelectionTo(selected);
}

void TodoListActivity::storeText(const std::string_view text) {
  auto& items = TODO_STORE.getItems();
  if (editor.mode() == todo::Editor::Mode::NewItem) {
    todo::Item item;
    do {
      item.id = todo::newItemId(items, static_cast<uint64_t>(esp_random()) << 32 | esp_random());
    } while (item.id.empty());
    item.created = true;
    todo::setLocalText(item, text);
    items.push_back(std::move(item));
    return;
  }
  if (editIndex >= items.size() || todo::trimmed(items[editIndex].text) == text) return;
  todo::setLocalText(items[editIndex], text);
  items[editIndex].edited = true;
}

bool TodoListActivity::finishTyping() {
  if (!editor.editing()) return false;
  const bool changed = !editor.text().empty();
  if (changed) storeText(editor.text());
  editor.close();
  return changed;
}

void TodoListActivity::saveList() {
  unsaved = !TODO_STORE.saveToFile();
  if (unsaved) LOG_ERR("TODO", "Could not save to-do list");
}

void TodoListActivity::openOnScreenKeyboard() {
  const auto& items = TODO_STORE.getItems();
  const int selected = nav.selected;
  if (selected < 0 || selected >= static_cast<int>(items.size())) return;
  setLandscape(false);
  editIndex = static_cast<size_t>(selected);
  startActivityForResult(std::make_unique<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_TODO_EDIT_ITEM),
                                                                 items[editIndex].text, todo::MAX_TEXT_BYTES),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) return;
                           bool changed;
                           {
                             RenderLock lock(*this);
                             // Through the editor, so both keyboards store a text the same way.
                             editor.beginEdit(std::get<KeyboardResult>(result.data).text);
                             changed = finishTyping();
                             fillRows();
                           }
                           if (changed) saveList();
                         });
}

void TodoListActivity::loop() {
  stepKeyboard();
  UiListActivity::loop();
  stepSync();
}

bool TodoListActivity::handleCustomInput() {
  // The power button takes over its short click here; holding it still sleeps (main.cpp).
  if (mappedInput.wasPowerSingleClick()) {
    askSync();
    return true;
  }
  if (syncBusy() || editor.editing()) return false;
  if (mappedInput.wasLongPressed(MappedInputManager::Button::Confirm, EDIT_HOLD_MS)) {
    editSelected();
    return true;
  }
  // A keyboard that was in use here and went to sleep is looked for again on any front button.
  if (lastKeyMs != 0 && shownKeyboard == KeyboardState::Off && mappedInput.getPressedFrontButton() >= 0) {
    bleturner::requestConnect();
  }
  return false;
}

void TodoListActivity::editSelected() {
  if (shownKeyboard == KeyboardState::Linked) {
    beginEdit();
  } else {
    openOnScreenKeyboard();
  }
}

void TodoListActivity::onRowLongPress(const int index) {
  if (syncBusy() || editor.editing()) return;
  nav.selected = index;
  editSelected();
}

// While typing, Confirm and Back do what Enter and Escape do.
bool TodoListActivity::handleButtons() {
  if (!editor.editing()) return UiListActivity::handleButtons();
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    handleKey(todo::Key::Escape, 0);
    return true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    handleKey(todo::Key::Enter, 0);
    return true;
  }
  return false;
}

void TodoListActivity::navigateButtons() {
  if (editor.editing()) return;
  if (!landscape) {
    UiListActivity::navigateButtons();
    return;
  }
  // The front buttons are a column on the right with Right at the top, so Right goes up whatever
  // Settings says about buttons following the orientation. Side Up is on the left, side Down on the right.
  using Button = MappedInputManager::Button;
  const auto& n = activeNav();
  ButtonNavigator::onPress({Button::Left, Button::Down},
                           [&] { moveSelectionTo(ButtonNavigator::nextIndex(n.selected, listCount())); });
  ButtonNavigator::onPress({Button::Right, Button::Up},
                           [&] { moveSelectionTo(ButtonNavigator::previousIndex(n.selected, listCount())); });
  buttonNavigator.onContinuous({Button::Left, Button::Down}, [&] {
    moveSelectionTo(ButtonNavigator::nextPageIndex(n.selected, listCount(), n.inputPageRows()));
  });
  buttonNavigator.onContinuous({Button::Right, Button::Up}, [&] {
    moveSelectionTo(ButtonNavigator::previousPageIndex(n.selected, listCount(), n.inputPageRows()));
  });
}

void TodoListActivity::activateIndex(const int index) {
  // The list is being replaced while a sync runs, until loop() has taken its result.
  if (syncBusy() || editor.editing()) return;
  nav.selected = index;
  auto& items = TODO_STORE.getItems();
  const size_t item = static_cast<size_t>(index);
  if (item >= items.size()) return;
  items[item].done = !items[item].done;
  rowItems[index].toggleChecked = items[item].done;
  saveList();
  requestUpdate();
}

void TodoListActivity::onBackButton() { activityManager.goHome(HomeMenuItem::TODO); }

const char* TodoListActivity::headerTitle() const { return tr(STR_TODO_LIST); }

void TodoListActivity::drawChrome() {
  GUI.drawHeader(renderer, UITheme::getInstance().getHeaderRect(renderer, true, false), headerTitle());
}

void TodoListActivity::drawFooter() {
  const bool typing = editor.editing();
  const char* back = typing ? tr(STR_CANCEL) : tr(STR_BACK);
  const char* confirm = typing ? tr(STR_OK_BUTTON) : tr(STR_SELECT);
  const char* up = typing ? "" : tr(STR_DIR_UP);
  const char* down = typing ? "" : tr(STR_DIR_DOWN);
  // mapLabels swaps the two when the buttons follow the orientation; navigateButtons() always does.
  const bool swap = landscape && !mappedInput.isNavDirectionSwapped();
  const auto labels = mappedInput.mapLabels(back, confirm, swap ? down : up, swap ? up : down);
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void TodoListActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  // In landscape the button hints are on the right, already outside the safe area.
  const int hintsHeight = landscape ? 0 : metrics.buttonHintsHeight;
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
                  static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + hintsHeight),
                  static_cast<int16_t>(safe.x)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  if (rowItems.empty()) {
    // No first item to carry the status heading: show it here, or what to do when idle.
    const bool idle = shownState == todosync::State::Idle && shownKeyboard == KeyboardState::Off;
    const char* message = idle ? tr(STR_TODO_EMPTY) : statusText();
    screen.centeredText(message, screen.theme().bodyText);
    return;
  }
  fui::ListProps props;
  props.items = rowItems.data();
  props.count = static_cast<uint16_t>(rowItems.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch | fui::InputLongPress;  // physical buttons stay in loop()
  wrapItemLabels(props, screen.theme().bodyText);
  if (editor.editing()) props.labelText.maxLines = TYPING_MAX_LINES;
  syncListViewport(screen, props);
  screen.list(props);
}
