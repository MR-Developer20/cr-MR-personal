#pragma once

#include <Jwpub.h>

#include <array>
#include <string>

#include "activities/UiListActivity.h"

// Today: the daily text, this week's midweek meeting and the Bible, read from the .jwpub
// files in the chosen language's folder (see TodayLibrary). Entering opens the daily text
// straight away; Back from it shows the rows. Texts open in the dictionary's styled text
// viewer. The language is chosen here only, with the tabs or the side buttons.
class TodayActivity final : public UiListActivity {
 public:
  TodayActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void loop() override;

 private:
  static constexpr freeink::ui::ActionId ACTION_LANGUAGE = ACTION_USER;

  int listCount() const override { return static_cast<int>(rows.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  void navigateButtons() override;
  void onBackButton() override;
  const char* headerTitle() const override;

  // Daily text or meeting row: opens the entry for today.
  void openDated(int index);
  void openBible();
  // Taps send ACTION_LANGUAGE with a bible::Language value.
  void buildLanguageTabs(UiScreen& screen) const;
  void switchLanguage();
  void resetStatuses();
  // Row subtitle: what the row opens, or why it could not open.
  void setStatus(int index, std::string status);

  std::array<freeink::ui::ListItem, 3> rows{};
  std::array<std::string, 3> statuses;  // the rows' subtitles point into these
  // The daily text opens by itself once per visit; Back from it shows the rows.
  bool dailyTextOpened = false;
};
