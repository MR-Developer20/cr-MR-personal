#pragma once

#include <JwCatalog.h>

#include <array>
#include <string>

#include "activities/UiListActivity.h"
#include "library/LibraryBleSync.h"

// Today > Library: the current and next publication of each kind, in the chosen language.
// A missing one downloads over Wi-Fi; the last row (or the power button) takes whatever the
// companion app has ready, over Bluetooth.
class TodayLibraryActivity final : public UiListActivity {
 public:
  TodayLibraryActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                       jwlib::Slot selected = jwlib::Slot::DailyCurrent);

  void onEnter() override;
  void onExit() override;
  void loop() override;
  bool preventAutoSleep() override { return librarysync::active(); }

 private:
  static constexpr freeink::ui::ActionId ACTION_LANGUAGE = ACTION_USER;
  static constexpr int ROW_FROM_APP = jwlib::SLOT_COUNT;
  static constexpr int ROW_COUNT = ROW_FROM_APP + 1;

  int listCount() const override { return ROW_COUNT; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  void navigateButtons() override;
  void onBackButton() override;
  const char* headerTitle() const override;

  // Labels and states of every row, from the date and the card.
  void refreshRows();
  void setStatus(int index, std::string status, bool immediate = false);
  void releaseFontCaches();
  void confirmDownloadAgain(int index);
  void switchLanguage();
  // Over Wi-Fi, choosing a network first when there is none.
  void download(int index);
  void runDownload(int index);
  void startTransfer();
  void followTransfer();
  std::string transferStatus() const;

  std::array<freeink::ui::ListItem, ROW_COUNT> rows{};
  std::array<std::string, ROW_COUNT> labels;
  std::array<std::string, ROW_COUNT> statuses;  // the rows' subtitles point into these
  const jwlib::Slot initialSlot;
  bool cancelDownload = false;
  bool leaveAfterCancel = false;
  bool usedWifi = false;
  // Waiting for the page turner's radio to stop before a transfer starts.
  bool transferAsked = false;
  unsigned long transferAskedMs = 0;
  bool watchingTransfer = false;
  librarysync::State shownState = librarysync::State::Idle;
  librarysync::Progress shownProgress;
};
