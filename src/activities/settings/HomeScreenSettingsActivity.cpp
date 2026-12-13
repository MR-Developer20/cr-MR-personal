#include "HomeScreenSettingsActivity.h"

#include <I18n.h>

#include <algorithm>
#include <iterator>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
constexpr unsigned long PICK_UP_HOLD_MS = 600;

constexpr StrId ENTRY_LABELS[home_menu::COUNT] = {
    StrId::STR_BROWSE_FILES, StrId::STR_LIBRARY, StrId::STR_HOME_SLOT_ENTRY, StrId::STR_FILE_TRANSFER,
    StrId::STR_TODO_LIST,    StrId::STR_TODAY,   StrId::STR_SETTINGS_TITLE,
};
}  // namespace

void HomeScreenSettingsActivity::onEnter() {
  UiListActivity::onEnter();
  std::copy(std::begin(SETTINGS.homeMenuOrder), std::end(SETTINGS.homeMenuOrder), std::begin(order));
  hidden = home_menu::sanitizeHidden(SETTINGS.homeMenuHidden);
  moving = -1;
  edited = false;
}

void HomeScreenSettingsActivity::onExit() {
  if (edited) {
    std::copy(std::begin(order), std::end(order), std::begin(SETTINGS.homeMenuOrder));
    SETTINGS.homeMenuHidden = hidden;
    SETTINGS.saveToFile();
  }
  Activity::onExit();
}

void HomeScreenSettingsActivity::activateIndex(const int index) {
  // The row stays on screen with new state; a lingering flash would gray it.
  app.clearTapFlash();
  if (index < 0 || index >= listCount()) return;
  if (moving >= 0) {
    // A tap while moving drops the entry on the tapped row.
    moveTo(index);
    moving = -1;
    requestUpdate();
    return;
  }
  nav.selected = index;
  const uint8_t entry = order[index];
  if (home_menu::canHide(entry)) {
    hidden = static_cast<uint8_t>(hidden ^ (1u << entry));
    edited = true;
  }
  requestUpdate();
}

void HomeScreenSettingsActivity::onRowLongPress(const int index) {
  app.clearTapFlash();
  if (index < 0 || index >= listCount()) return;
  moving = index;
  moveSelectionTo(index);
}

void HomeScreenSettingsActivity::moveTo(const int index) {
  const int dir = index > moving ? 1 : -1;
  while (moving != index) {
    const int next = home_menu::moveEntry(order, moving, dir);
    if (next == moving) break;
    moving = next;
    edited = true;
  }
  moveSelectionTo(moving);
}

bool HomeScreenSettingsActivity::handleButtons() {
  if (moving >= 0) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) ||
        mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      moving = -1;
      requestUpdate();
      return true;
    }
    return false;
  }
  // Fires mid-hold; wasLongPressed() suppresses the release, so the hold does
  // not also toggle the row.
  if (mappedInput.wasLongPressed(MappedInputManager::Button::Confirm, PICK_UP_HOLD_MS)) {
    onRowLongPress(nav.selected);
    return true;
  }
  return UiListActivity::handleButtons();
}

void HomeScreenSettingsActivity::navigateButtons() {
  if (moving < 0) {
    UiListActivity::navigateButtons();
    return;
  }
  buttonNavigator.onNextPress([this] { moveTo(moving + 1); });
  buttonNavigator.onPreviousPress([this] { moveTo(moving - 1); });
}

void HomeScreenSettingsActivity::drawFooter() {
  const auto labels = moving >= 0
                          ? mappedInput.mapLabels(tr(STR_DROP), tr(STR_DROP), tr(STR_DIR_UP), tr(STR_DIR_DOWN))
                          : mappedInput.mapLabels(tr(STR_BACK), tr(STR_TOGGLE), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void HomeScreenSettingsActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                static_cast<int16_t>(metrics.buttonHintsHeight), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  for (int i = 0; i < listCount(); ++i) {
    auto& row = rows[i];
    const uint8_t entry = order[i];
    row = fui::ListItem{};
    row.label = I18N.get(ENTRY_LABELS[entry]);
    row.actionValue = static_cast<int16_t>(i);
    if (i == moving) {
      row.value = tr(STR_HOME_MOVING);
      row.bold = true;
    } else if (!home_menu::canHide(entry)) {
      row.value = tr(STR_ALWAYS);
    } else {
      GUI.setCheckboxRow(row, (hidden & (1u << entry)) == 0);
    }
  }
  rows[0].sectionHeading = mappedInput.hasTouch() ? tr(STR_HOME_SCREEN_HINT_TOUCH) : tr(STR_HOME_SCREEN_HINT);

  fui::ListProps props;
  props.items = rows;
  props.count = static_cast<uint16_t>(listCount());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch | fui::InputLongPress;
  syncListViewport(screen, props);
  screen.list(props);
}
