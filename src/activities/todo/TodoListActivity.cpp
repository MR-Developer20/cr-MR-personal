#include "TodoListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include "TodoStore.h"
#include "activities/ActivityManager.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
// How long leaving the screen waits for a sync's radio to stop. ActivityManager already waits for
// it before a screen change; this only covers sleep, which skips that wait.
constexpr uint32_t STOP_TIMEOUT_MS = 5000;

// Long items wrap onto a second line, which ends in an ellipsis. The checkbox is narrow, so the
// text runs up to it instead of being balanced against it.
void wrapItemLabels(fui::ListProps& props, const fui::TextStyle& body) {
  props.labelText = body;
  props.labelText.maxLines = 2;
  props.balanceWrappedLabelWithValue = false;
}
}  // namespace

TodoListActivity::TodoListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("TodoList", renderer, mappedInput) {}

void TodoListActivity::onEnter() {
  UiListActivity::onEnter();
  TODO_STORE.loadFromFile();
  shownState = todosync::State::Idle;
  watchingSync = false;
  lastSyncTruncated = false;
  rebuildRows();
  nav.selected = 0;
}

// Runs with the render lock held (ActivityManager::exitActivity).
void TodoListActivity::onExit() {
  if (!todosync::stop(STOP_TIMEOUT_MS)) LOG_ERR("TODO", "Sync still stopping on exit");
  // A sync this visit started that finished but was not shown yet still updates the list.
  if (watchingSync && takeSyncResult() && !TODO_STORE.saveToFile()) LOG_ERR("TODO", "Could not save synced list");
  std::vector<fui::ListItem>().swap(rowItems);
  TODO_STORE.release();
  UiListActivity::onExit();
}

void TodoListActivity::rebuildRows() {
  RenderLock lock(*this);
  const auto& items = TODO_STORE.getItems();
  rowItems.clear();
  rowItems.reserve(items.size());

  for (size_t i = 0; i < items.size(); ++i) {
    fui::ListItem row;
    row.label = items[i].text.c_str();
    row.toggle = true;
    row.toggleChecked = items[i].done;
    row.actionValue = static_cast<int16_t>(i);
    rowItems.push_back(row);
  }
  if (!rowItems.empty()) rowItems[0].sectionHeading = syncStatusText();
}

const char* TodoListActivity::syncStatusText() const {
  switch (shownState) {
    case todosync::State::Searching:
      return tr(STR_TODO_SEARCHING);
    case todosync::State::Exchanging:
      return tr(STR_TODO_SYNCING);
    case todosync::State::Done:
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

void TodoListActivity::startSync() {
  // A sync that just ended still has its result waiting for loop().
  if (watchingSync || todosync::active()) return;
  watchingSync = todosync::start(TODO_STORE.getItems());
  shownState = watchingSync ? todosync::State::Searching : todosync::State::Failed;
  rebuildRows();
  // The status heading sits above the first item.
  if (!rowItems.empty()) moveSelectionTo(0);
}

// Caller holds the render lock or is the only one touching the rows: their labels point
// into the items being replaced.
bool TodoListActivity::takeSyncResult() {
  std::vector<todo::Item> remote;
  bool truncated = false;
  if (!todosync::takeResult(remote, truncated)) return false;
  todo::adoptSnapshot(TODO_STORE.getItems(), std::move(remote));
  lastSyncTruncated = truncated;
  return true;
}

void TodoListActivity::loop() {
  UiListActivity::loop();
  if (!watchingSync) return;

  const todosync::State state = todosync::state();
  if (state == todosync::State::Done || state == todosync::State::Failed) {
    watchingSync = false;
    if (state == todosync::State::Done) {
      bool changed;
      {
        RenderLock lock(*this);
        changed = takeSyncResult();
        // The rows point into the old items until they are rebuilt.
        rowItems.clear();
      }
      if (changed && !TODO_STORE.saveToFile()) LOG_ERR("TODO", "Could not save synced list");
      LOG_INF("TODO", "Synced %zu items", TODO_STORE.getItems().size());
    }
  } else if (state == shownState) {
    return;
  }
  shownState = state;
  rebuildRows();
  // Show the status heading above the first item; the list may have been scrolled meanwhile.
  moveSelectionTo(0);
}

// The power button takes over its short click here; holding it still sleeps (main.cpp).
bool TodoListActivity::handleCustomInput() {
  if (!mappedInput.wasPowerSingleClick()) return false;
  startSync();
  requestUpdate();
  return true;
}

void TodoListActivity::activateIndex(const int index) {
  nav.selected = index;
  // The list is being replaced while a sync runs, until loop() has taken its result.
  if (watchingSync || todosync::active()) return;
  auto& items = TODO_STORE.getItems();
  const size_t item = static_cast<size_t>(index);
  if (item >= items.size()) return;
  items[item].done = !items[item].done;
  rowItems[index].toggleChecked = items[item].done;
  if (!TODO_STORE.saveToFile()) LOG_ERR("TODO", "Could not save to-do list");
  requestUpdate();
}

void TodoListActivity::onBackButton() { activityManager.goHome(HomeMenuItem::TODO); }

const char* TodoListActivity::headerTitle() const { return tr(STR_TODO_LIST); }

void TodoListActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
                  static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.buttonHintsHeight),
                  static_cast<int16_t>(safe.x)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  if (rowItems.empty()) {
    // No first item to carry the status heading: show it here, or what to do when idle.
    const char* message = shownState == todosync::State::Idle ? tr(STR_TODO_EMPTY) : syncStatusText();
    screen.centeredText(message, screen.theme().bodyText);
    return;
  }
  fui::ListProps props;
  props.items = rowItems.data();
  props.count = static_cast<uint16_t>(rowItems.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  wrapItemLabels(props, screen.theme().bodyText);
  syncListViewport(screen, props);
  screen.list(props);
}
