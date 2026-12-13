#pragma once

#include <Jwpub.h>

#include <array>

#include "activities/UiListActivity.h"

// Today: the daily text and this week's midweek meeting, read from the es and mwb
// .jwpub files on the SD card by date. Opening a row shows the entry in the
// dictionary's styled text viewer.
class TodayActivity final : public UiListActivity {
 public:
  TodayActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;

 private:
  int listCount() const override { return static_cast<int>(rows.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  const char* headerTitle() const override;

  void open(int index);
  // Row subtitle: why the row could not open, or nullptr.
  void setStatus(int index, const char* status);

  std::array<freeink::ui::ListItem, 2> rows{};
};
