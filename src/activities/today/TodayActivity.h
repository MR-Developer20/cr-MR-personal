#pragma once

#include <JwCatalog.h>
#include <Jwpub.h>

#include <array>
#include <string>

#include "activities/UiListActivity.h"

// Today: the daily text, this week's midweek and weekend meetings, the Bible and the
// Library, read from the .jwpub files in the chosen language's folder (see TodayLibrary).
// Texts open in the dictionary's styled text viewer. The language is chosen here and in the
// Library, with the tabs or the side buttons.
class TodayActivity final : public UiListActivity {
 public:
  TodayActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;

 private:
  static constexpr freeink::ui::ActionId ACTION_LANGUAGE = ACTION_USER;

  int listCount() const override { return static_cast<int>(rows.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  void navigateButtons() override;
  void onBackButton() override;
  const char* headerTitle() const override;

  // Daily text or meeting row: opens the entry for today. A long entry is shown in parts;
  // `atEnd` opens the part on its last page.
  void openDated(int index, int part = 0, bool atEnd = false);
  void openBible();
  void openLibrary(jwlib::Slot selected);
  // Says why a text could not open and offers the Library.
  void offerLibrary(int index, jwlib::Slot slot);
  void switchLanguage();
  void resetStatuses();
  // Row subtitle: what the row opens, or why it could not open.
  void setStatus(int index, std::string status);

  std::array<freeink::ui::ListItem, 5> rows{};
  std::array<std::string, 5> statuses;  // the rows' subtitles point into these
};
