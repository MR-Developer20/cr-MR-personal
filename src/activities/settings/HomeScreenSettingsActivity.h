#pragma once

#include <I18n.h>

#include "HomeMenuLayout.h"
#include "activities/UiListActivity.h"

// Shows, hides and reorders the Home menu entries. Select toggles an entry;
// holding Select (or a touch long-press) picks it up, Up/Down move it, and
// Select or Back drops it. Saved on exit.
class HomeScreenSettingsActivity final : public UiListActivity {
 public:
  HomeScreenSettingsActivity(GfxRenderer& renderer, MappedInputManager& input)
      : UiListActivity("HomeScreenSettings", renderer, input, /*wantsTouchLongPress=*/true) {}

  void onEnter() override;
  void onExit() override;

 private:
  int listCount() const override { return home_menu::COUNT; }
  const char* headerTitle() const override { return tr(STR_HOME_SCREEN); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  bool handleButtons() override;
  void navigateButtons() override;
  void drawFooter() override;

  void moveTo(int index);

  freeink::ui::ListItem rows[home_menu::COUNT]{};
  home_menu::Order order{};
  uint8_t hidden = 0;
  // Index of the entry being moved, or -1.
  int moving = -1;
  bool edited = false;
};
