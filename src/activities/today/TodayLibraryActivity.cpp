#include "TodayLibraryActivity.h"

#include <Arduino.h>
#include <BlePageTurner.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <TrustedTime.h>
#include <WiFi.h>

#include <cstdio>
#include <utility>

#include "LanguageTabs.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "TodayLibrary.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/reader/ReaderUtils.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/UITheme.h"
#include "library/LibraryDownload.h"

namespace fui = freeink::ui;

namespace {

// How long the page turner's radio gets to stop before a transfer gives up.
constexpr unsigned long RADIO_HANDOVER_MS = 5000;
constexpr uint32_t STOP_TIMEOUT_MS = 3000;

bool wifiConnected() { return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0); }

std::string slotPath(const jwlib::Publication& publication) {
  return std::string("/jwpub/") + today::languageCode() + "/" + publication.fileName;
}

}  // namespace

TodayLibraryActivity::TodayLibraryActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                           const jwlib::Slot selected)
    : UiListActivity("TodayLibrary", renderer, mappedInput), initialSlot(selected) {}

void TodayLibraryActivity::onEnter() {
  UiListActivity::onEnter();
  app.on(
      ACTION_LANGUAGE,
      [](const fui::ActionEvent& event, void* user) {
        if (event.value != static_cast<int16_t>(today::language())) {
          static_cast<TodayLibraryActivity*>(user)->switchLanguage();
        }
      },
      this);
  for (int i = 0; i < ROW_COUNT; ++i) rows[i].actionValue = static_cast<int16_t>(i);
  refreshRows();
  nav.selected = static_cast<int>(initialSlot);
}

void TodayLibraryActivity::onExit() {
  if (!librarysync::stop(STOP_TIMEOUT_MS)) LOG_ERR("LIB", "Transfer still stopping on exit");
  librarysync::acknowledge();
  Activity::onExit();
  // A Wi-Fi session leaves the heap in pieces; restarting is how the other screens clear it.
  // `usedWifi` as well: a transfer turns the radio off again.
  if (usedWifi || WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    silentRestart();
  }
}

void TodayLibraryActivity::refreshRows() {
  const uint32_t date = today::localDateToday();
  for (int i = 0; i < jwlib::SLOT_COUNT; ++i) {
    const auto slot = static_cast<jwlib::Slot>(i);
    const char* kind = tr(STR_TODAY_DAILY_TEXT);
    if (slot == jwlib::Slot::MidweekCurrent || slot == jwlib::Slot::MidweekNext) kind = tr(STR_TODAY_MEETING);
    if (slot == jwlib::Slot::WeekendCurrent || slot == jwlib::Slot::WeekendNext) kind = tr(STR_TODAY_WEEKEND);

    jwlib::Publication publication;
    labels[i] = kind;
    if (!jwlib::publicationFor(slot, date, today::languageCode(), publication)) {
      statuses[i] = tr(STR_TODAY_CLOCK_NOT_SET);
    } else {
      char issue[16];
      if (publication.month == 0) {
        snprintf(issue, sizeof(issue), " %u", publication.year);
      } else {
        snprintf(issue, sizeof(issue), " %02u/%u", publication.month, publication.year);
      }
      labels[i] += issue;
      statuses[i] =
          Storage.exists(slotPath(publication).c_str()) ? tr(STR_TODAY_ON_DEVICE) : tr(STR_TODAY_NOT_DOWNLOADED);
    }
  }
  labels[ROW_FROM_APP] = tr(STR_TODAY_FROM_APP);
  statuses[ROW_FROM_APP] = tr(STR_TODAY_FROM_APP_HINT);
  for (int i = 0; i < ROW_COUNT; ++i) {
    rows[i].label = labels[i].c_str();
    rows[i].subtitle = statuses[i].c_str();
  }
}

void TodayLibraryActivity::setStatus(const int index, std::string status, const bool immediate) {
  {
    RenderLock lock(*this);
    statuses[index] = std::move(status);
    rows[index].subtitle = statuses[index].c_str();
  }
  requestUpdate(immediate);
}

void TodayLibraryActivity::releaseFontCaches() {
  RenderLock lock(*this);
  if (auto* fcm = renderer.getFontCacheManager()) fcm->releaseSdFontCaches();
}

void TodayLibraryActivity::switchLanguage() {
  if (librarysync::active() || transferAsked) return;
  {
    RenderLock lock(*this);
    today::switchLanguage();
    refreshRows();
  }
  requestUpdate();
}

void TodayLibraryActivity::activateIndex(const int index) {
  if (index < 0 || index >= ROW_COUNT || librarysync::active() || transferAsked) return;
  nav.selected = index;
  app.clearTapFlash();
  if (index == ROW_FROM_APP) {
    startTransfer();
    return;
  }
  jwlib::Publication publication;
  // With the clock never set there is no publication yet; choosing a network sets it.
  if (jwlib::publicationFor(static_cast<jwlib::Slot>(index), today::localDateToday(), today::languageCode(),
                            publication) &&
      Storage.exists(slotPath(publication).c_str())) {
    confirmDownloadAgain(index);
    return;
  }
  download(index);
}

// For a file on the card that Today cannot read.
void TodayLibraryActivity::confirmDownloadAgain(const int index) {
  auto confirm = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, labels[index], statuses[index],
                                                         tr(STR_BACK), tr(STR_TODAY_DOWNLOAD_AGAIN));
  if (!confirm) {
    LOG_ERR("LIB", "OOM: download again");
    return;
  }
  startActivityForResult(std::move(confirm), [this, index](const ActivityResult& result) {
    if (!result.isCancelled) download(index);
    requestUpdate();
  });
}

void TodayLibraryActivity::download(const int index) {
  // From here on the radio may be used, so leaving restarts to clear the heap.
  usedWifi = true;
  if (wifiConnected()) {
    runDownload(index);
    return;
  }
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    LOG_ERR("LIB", "OOM: Wi-Fi selection");
    setStatus(index, tr(STR_MEMORY_ERROR));
    return;
  }
  startActivityForResult(std::move(wifi), [this, index](const ActivityResult& result) {
    if (result.isCancelled) {
      RenderLock lock(*this);
      refreshRows();
    } else {
      runDownload(index);
    }
  });
}

void TodayLibraryActivity::runDownload(const int index) {
  jwlib::Publication publication;
  // Joining a network only starts the time sync; a clock that was never set has to wait for it.
  if (today::localDateToday() == 0) trustedtime::syncNow(5000);
  // Again: the date can change what the row means.
  {
    RenderLock lock(*this);
    refreshRows();
  }
  if (!jwlib::publicationFor(static_cast<jwlib::Slot>(index), today::localDateToday(), today::languageCode(),
                             publication)) {
    setStatus(index, tr(STR_DOWNLOAD_FAILED));
    return;
  }
  setStatus(index, tr(STR_DOWNLOADING));
  requestUpdateAndWait();
  // Rebuildable font caches hold memory the TLS session needs.
  releaseFontCaches();

  cancelDownload = false;
  leaveAfterCancel = false;
  int shownPercent = 0;
  const auto progress = [this, index, &shownPercent](const size_t done, const size_t total) {
    mappedInput.update(true);
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) cancelDownload = true;
    if (mappedInput.wasHomeGesture()) cancelDownload = leaveAfterCancel = true;
    const int percent = total > 0 ? static_cast<int>(static_cast<uint64_t>(done) * 100 / total) : 0;
    // E-ink refreshes are slow: every tenth is enough.
    if (percent < shownPercent + 10) return;
    shownPercent = percent;
    char text[64];
    snprintf(text, sizeof(text), "%s %d%%", tr(STR_DOWNLOADING), percent);
    // The download holds the loop, so the usual deferred redraw would not happen.
    setStatus(index, text, true);
  };
  const auto result = librarydownload::download(publication, today::languageCode(), progress, &cancelDownload);
  if (leaveAfterCancel) {
    onGoHome();
    return;
  }

  const char* status = tr(STR_DOWNLOAD_FAILED);
  switch (result) {
    case librarydownload::Result::Ok:
      status = tr(STR_TODAY_ON_DEVICE);
      break;
    case librarydownload::Result::NotAvailable:
      status = tr(STR_TODAY_NOT_AVAILABLE);
      break;
    case librarydownload::Result::Cancelled:
      status = tr(STR_TODAY_NOT_DOWNLOADED);
      break;
    case librarydownload::Result::LowMemory:
      status = tr(STR_MEMORY_ERROR);
      break;
    case librarydownload::Result::Network:
    case librarydownload::Result::Card:
    case librarydownload::Result::Damaged:
      break;
  }
  setStatus(index, status);
}

void TodayLibraryActivity::startTransfer() {
  // Bluetooth needs the memory Wi-Fi holds.
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    WiFi.mode(WIFI_OFF);
  }
  releaseFontCaches();
  transferAsked = true;
  transferAskedMs = millis();
  shownState = librarysync::State::Searching;
  setStatus(ROW_FROM_APP, tr(STR_TODAY_APP_SEARCHING));
}

std::string TodayLibraryActivity::transferStatus() const {
  char text[96];
  switch (shownState) {
    case librarysync::State::Searching:
      return tr(STR_TODAY_APP_SEARCHING);
    case librarysync::State::Receiving: {
      const unsigned percent =
          shownProgress.totalBytes
              ? static_cast<unsigned>(shownProgress.receivedBytes * 100ULL / shownProgress.totalBytes)
              : 0;
      snprintf(text, sizeof(text), tr(STR_TODAY_APP_RECEIVING), shownProgress.file, shownProgress.files, percent);
      return text;
    }
    case librarysync::State::Done:
      if (librarysync::receivedFiles() == 0) return tr(STR_TODAY_APP_NOTHING);
      snprintf(text, sizeof(text), tr(STR_TODAY_APP_DONE), librarysync::receivedFiles());
      return text;
    case librarysync::State::Failed:
      switch (librarysync::failure()) {
        case librarysync::Failure::NotFound:
          return tr(STR_TODAY_APP_NOT_FOUND);
        case librarysync::Failure::LowMemory:
          return tr(STR_MEMORY_ERROR);
        case librarysync::Failure::RadioBusy:
          return tr(STR_TODO_RADIO_BUSY);
        case librarysync::Failure::RadioStart:
        case librarysync::Failure::Unsupported:
          return tr(STR_BT_START_FAILED);
        default:
          return tr(STR_TODAY_APP_FAILED);
      }
    case librarysync::State::Idle:
      break;
  }
  return tr(STR_TODAY_FROM_APP_HINT);
}

void TodayLibraryActivity::followTransfer() {
  if (transferAsked) {
    // The page turner's radio stops first; one that does not is reported by start().
    if (!bleturner::stopNow(0) && millis() - transferAskedMs < RADIO_HANDOVER_MS) return;
    transferAsked = false;
    watchingTransfer = librarysync::start();
    if (!watchingTransfer) {
      shownState = librarysync::State::Failed;
      setStatus(ROW_FROM_APP, transferStatus());
    }
    return;
  }
  if (!watchingTransfer) return;

  const librarysync::State state = librarysync::state();
  const librarysync::Progress progress = librarysync::progress();
  const bool ended = state == librarysync::State::Done || state == librarysync::State::Failed;
  const auto tenth = [](const librarysync::Progress& p) {
    return p.totalBytes ? static_cast<uint32_t>(p.receivedBytes * 10ULL / p.totalBytes) : 0;
  };
  // Every tenth is enough for e-ink, and fewer refreshes leave the radio more time.
  if (!ended && state == shownState && progress.file == shownProgress.file && tenth(progress) == tenth(shownProgress)) {
    return;
  }
  shownState = state;
  shownProgress = progress;
  std::string status = transferStatus();
  if (ended) {
    watchingTransfer = false;
    RenderLock lock(*this);
    refreshRows();
  }
  setStatus(ROW_FROM_APP, std::move(status));
  if (ended) librarysync::acknowledge();
}

void TodayLibraryActivity::loop() {
  UiListActivity::loop();
  followTransfer();
}

bool TodayLibraryActivity::handleCustomInput() {
  // A short click starts a transfer, unless the settings make it sleep the device: then main.cpp
  // takes it first, and the row does the same.
  if (mappedInput.wasPowerSingleClick()) {
    if (!librarysync::active() && !transferAsked) {
      nav.selected = ROW_FROM_APP;
      startTransfer();
    }
    return true;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Up) ||
      mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    switchLanguage();
    return true;
  }
  return false;
}

void TodayLibraryActivity::navigateButtons() {
  // Front buttons only: the side buttons switch the language.
  const auto front = ReaderUtils::getFrontPageTurnButtons(mappedInput);
  buttonNavigator.onPressAndContinuous(
      {front.next}, [this] { moveSelectionTo(ButtonNavigator::nextIndex(nav.selected, listCount())); });
  buttonNavigator.onPressAndContinuous(
      {front.previous}, [this] { moveSelectionTo(ButtonNavigator::previousIndex(nav.selected, listCount())); });
}

void TodayLibraryActivity::onBackButton() { finish(); }

const char* TodayLibraryActivity::headerTitle() const { return tr(STR_TODAY_LIBRARY); }

void TodayLibraryActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
                  static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.buttonHintsHeight),
                  static_cast<int16_t>(safe.x)});
  today::buildLanguageTabs(screen, renderer, mappedInput, ACTION_LANGUAGE);

  fui::ListProps props;
  props.items = rows.data();
  props.count = static_cast<uint16_t>(rows.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 2;
  syncListViewport(screen, props);
  screen.list(props);
}
