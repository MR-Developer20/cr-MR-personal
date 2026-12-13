#include "TodayActivity.h"

#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <TrustedTime.h>

#include <algorithm>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

#include "activities/ActivityManager.h"
#include "activities/reader/DictionaryDefinitionActivity.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {

constexpr int ROW_DAILY_TEXT = 0;
constexpr int ROW_MEETING = 1;
// Per kind; only paths are kept, so this just bounds a card full of matching names.
constexpr size_t MAX_CANDIDATES = 64;
constexpr size_t MAX_NAME_BYTES = 128;

// Today's local date as YYYYMMDD, or 0 while the clock has never been set.
uint32_t localDateToday() {
  const int64_t now = trustedtime::trustedNow();
  if (now == 0) return 0;
  const time_t t = static_cast<time_t>(now);
  struct tm local{};
  if (!localtime_r(&t, &local)) return 0;
  return static_cast<uint32_t>((local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday);
}

// .jwpub files of `kind` in the SD root and its folders one level down (hidden ones skipped).
void collectFiles(const Jwpub::DatedKind kind, std::vector<std::string>& out) {
  std::vector<std::string> folders{"/"};
  char name[MAX_NAME_BYTES];
  for (size_t f = 0; f < folders.size() && out.size() < MAX_CANDIDATES; ++f) {
    auto dir = Storage.open(folders[f].c_str());
    if (!dir || !dir.isDirectory()) continue;
    const std::string prefix = folders[f] == "/" ? "/" : folders[f] + "/";
    for (auto entry = dir.openNextFile(); entry && out.size() < MAX_CANDIDATES; entry = dir.openNextFile()) {
      entry.getName(name, sizeof(name));
      if (name[0] == '.') continue;
      if (entry.isDirectory()) {
        if (f == 0) folders.push_back(prefix + name);
      } else if (Jwpub::datedKindOf(name) == kind) {
        out.push_back(prefix + name);
      }
    }
  }
}

// Each candidate's database is extracted on first use, so skip files that cannot cover
// today: keep the two newest files whose names start on or before today (a workbook's
// last week runs into the next issue's first days), then later ones, oldest first.
// Files without a date in the name go last.
void orderCandidates(std::vector<std::string>& files, const uint32_t today) {
  std::vector<std::pair<uint32_t, std::string>> dated;
  dated.reserve(files.size());
  uint32_t newest = 0;
  uint32_t previous = 0;
  for (auto& path : files) {
    const size_t slash = path.find_last_of('/');
    const uint32_t start = Jwpub::datedNameStart(std::string_view(path).substr(slash + 1));
    if (start != 0 && start <= today && start != newest) {
      if (start > newest) {
        previous = newest;
        newest = start;
      } else if (start > previous) {
        previous = start;
      }
    }
    dated.emplace_back(start == 0 ? UINT32_MAX : start, std::move(path));
  }
  std::sort(dated.begin(), dated.end());
  files.clear();
  for (auto& [start, path] : dated) {
    if (start >= previous) files.push_back(std::move(path));
  }
}

}  // namespace

TodayActivity::TodayActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("Today", renderer, mappedInput) {}

void TodayActivity::onEnter() {
  UiListActivity::onEnter();
  rows[ROW_DAILY_TEXT].label = tr(STR_TODAY_DAILY_TEXT);
  rows[ROW_MEETING].label = tr(STR_TODAY_MEETING);
  const bool clockSet = localDateToday() != 0;
  rows[ROW_DAILY_TEXT].subtitle = clockSet ? tr(STR_TODAY_DAILY_TEXT_HINT) : tr(STR_TODAY_CLOCK_NOT_SET);
  rows[ROW_MEETING].subtitle = clockSet ? tr(STR_TODAY_MEETING_HINT) : tr(STR_TODAY_CLOCK_NOT_SET);
  for (size_t i = 0; i < rows.size(); ++i) {
    rows[i].actionValue = static_cast<int16_t>(i);
  }
  nav.selected = 0;
  dailyTextOpened = false;
}

void TodayActivity::loop() {
  // Opened from loop() rather than onEnter(), once the list has been set up to return to.
  if (!dailyTextOpened) {
    dailyTextOpened = true;
    if (localDateToday() != 0) {
      nav.selected = ROW_DAILY_TEXT;
      open(ROW_DAILY_TEXT);
      return;
    }
  }
  UiListActivity::loop();
}

void TodayActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount()) return;
  nav.selected = index;
  app.clearTapFlash();
  open(index);
}

void TodayActivity::open(const int index) {
  const uint32_t today = localDateToday();
  if (today == 0) {
    setStatus(index, tr(STR_TODAY_CLOCK_NOT_SET));
    return;
  }

  std::vector<std::string> files;
  Jwpub::DatedEntry entry;
  Jwpub::DatedResult result = Jwpub::DatedResult::None;
  bool anyFile = false;
  {
    // The render task must not draw while the framebuffer is lent out.
    RenderLock lock(*this);
    GUI.drawPopup(renderer, tr(STR_LOADING_POPUP));
    // Lend the framebuffer's 48 KB to the lookup (the inflate window claims from it).
    GfxRenderer::FrameBufferLoan loan(renderer);
    collectFiles(index == ROW_DAILY_TEXT ? Jwpub::DatedKind::DailyText : Jwpub::DatedKind::MeetingWorkbook, files);
    anyFile = !files.empty();
    orderCandidates(files, today);
    Jwpub::DatedEntry upcoming;
    bool readFailed = false;
    for (const auto& path : files) {
      Jwpub book(path, "/.crosspoint");
      Jwpub::DatedEntry candidate;
      const Jwpub::DatedResult r = book.findDatedEntry(today, candidate);
      if (r == Jwpub::DatedResult::Covering) {
        entry = std::move(candidate);
        result = r;
        break;
      }
      if (r == Jwpub::DatedResult::Upcoming && (upcoming.firstDate == 0 || candidate.firstDate < upcoming.firstDate)) {
        upcoming = std::move(candidate);
      }
      readFailed |= r == Jwpub::DatedResult::Error;
    }
    if (result != Jwpub::DatedResult::Covering) {
      if (upcoming.firstDate != 0) {
        entry = std::move(upcoming);
        result = Jwpub::DatedResult::Upcoming;
      } else if (readFailed) {
        result = Jwpub::DatedResult::Error;
      }
    }
  }

  if (result != Jwpub::DatedResult::Covering && result != Jwpub::DatedResult::Upcoming) {
    LOG_INF("TODAY", "No entry for %lu in %zu file(s)", static_cast<unsigned long>(today), files.size());
    const char* noFile = index == ROW_DAILY_TEXT ? tr(STR_TODAY_NO_ES_FILE) : tr(STR_TODAY_NO_MWB_FILE);
    setStatus(index, !anyFile                              ? noFile
                     : result == Jwpub::DatedResult::Error ? tr(STR_TODAY_UNREADABLE)
                                                           : tr(STR_TODAY_NO_ENTRY));
    return;
  }
  setStatus(index, index == ROW_DAILY_TEXT ? tr(STR_TODAY_DAILY_TEXT_HINT) : tr(STR_TODAY_MEETING_HINT));
  if (result == Jwpub::DatedResult::Upcoming) {
    // Pasted into markup as is: the string must not contain '<' or '&'.
    entry.html.insert(0, std::string("<p><em>") + tr(STR_TODAY_UPCOMING) + "</em></p>");
  }
  auto viewer = makeUniqueNoThrow<DictionaryDefinitionActivity>(renderer, mappedInput, rows[index].label,
                                                                std::move(entry.html), /*htmlDefinition=*/true);
  if (!viewer) {
    LOG_ERR("TODAY", "OOM: entry viewer");
    return;
  }
  startActivityForResult(std::move(viewer), [this](const ActivityResult&) { requestUpdate(); });
}

void TodayActivity::setStatus(const int index, const char* status) {
  {
    RenderLock lock(*this);
    rows[index].subtitle = status;
  }
  requestUpdate();
}

void TodayActivity::onBackButton() { activityManager.goHome(HomeMenuItem::TODAY); }

const char* TodayActivity::headerTitle() const { return tr(STR_TODAY); }

void TodayActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
                  static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.buttonHintsHeight),
                  static_cast<int16_t>(safe.x)});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  fui::ListProps props;
  props.items = rows.data();
  props.count = static_cast<uint16_t>(rows.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  // Status lines name the missing file; let them wrap instead of being cut.
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 2;
  syncListViewport(screen, props);
  screen.list(props);
}
