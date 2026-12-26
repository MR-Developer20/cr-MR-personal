#include "TodayActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <TrustedTime.h>

#include <algorithm>
#include <ctime>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "BibleActivity.h"
#include "MappedInputManager.h"
#include "TodayLibrary.h"
#include "activities/ActivityManager.h"
#include "activities/reader/DictionaryDefinitionActivity.h"
#include "activities/reader/ReaderUtils.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {

constexpr int ROW_DAILY_TEXT = 0;
constexpr int ROW_MEETING = 1;
constexpr int ROW_BIBLE = 2;
constexpr int TOUCH_TAB_BAR_HEIGHT = 50;
// Indexed by bible::Language. In the languages themselves, so not translated.
constexpr const char* TEXT_LANGUAGES[] = {"English", "Español"};

// Today's local date as YYYYMMDD, or 0 while the clock has never been set.
uint32_t localDateToday() {
  const int64_t now = trustedtime::trustedNow();
  if (now == 0) return 0;
  const time_t t = static_cast<time_t>(now);
  struct tm local{};
  if (!localtime_r(&t, &local)) return 0;
  return static_cast<uint32_t>((local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday);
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
  app.on(
      ACTION_LANGUAGE,
      [](const fui::ActionEvent& event, void* user) {
        if (event.value != static_cast<int16_t>(today::language())) static_cast<TodayActivity*>(user)->switchLanguage();
      },
      this);
  rows[ROW_DAILY_TEXT].label = tr(STR_TODAY_DAILY_TEXT);
  rows[ROW_MEETING].label = tr(STR_TODAY_MEETING);
  rows[ROW_BIBLE].label = tr(STR_TODAY_BIBLE);
  for (size_t i = 0; i < rows.size(); ++i) {
    rows[i].actionValue = static_cast<int16_t>(i);
  }
  resetStatuses();
  nav.selected = 0;
  dailyTextOpened = false;
}

void TodayActivity::resetStatuses() {
  const bool clockSet = localDateToday() != 0;
  statuses[ROW_DAILY_TEXT] = clockSet ? tr(STR_TODAY_DAILY_TEXT_HINT) : tr(STR_TODAY_CLOCK_NOT_SET);
  statuses[ROW_MEETING] = clockSet ? tr(STR_TODAY_MEETING_HINT) : tr(STR_TODAY_CLOCK_NOT_SET);
  statuses[ROW_BIBLE] = tr(STR_TODAY_BIBLE_HINT);
  for (size_t i = 0; i < rows.size(); ++i) {
    rows[i].subtitle = statuses[i].c_str();
  }
}

void TodayActivity::loop() {
  // Opened from loop() rather than onEnter(), once the list has been set up to return to.
  if (!dailyTextOpened) {
    dailyTextOpened = true;
    if (localDateToday() != 0) {
      nav.selected = ROW_DAILY_TEXT;
      openDated(ROW_DAILY_TEXT);
      return;
    }
  }
  UiListActivity::loop();
}

void TodayActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount()) return;
  nav.selected = index;
  app.clearTapFlash();
  if (index == ROW_BIBLE) {
    openBible();
  } else {
    openDated(index);
  }
}

bool TodayActivity::handleCustomInput() {
  if (!mappedInput.wasPressed(MappedInputManager::Button::Up) &&
      !mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    return false;
  }
  switchLanguage();
  return true;
}

void TodayActivity::navigateButtons() {
  // Front buttons only: the side buttons switch the language.
  const auto front = ReaderUtils::getFrontPageTurnButtons(mappedInput);
  buttonNavigator.onPressAndContinuous(
      {front.next}, [this] { moveSelectionTo(ButtonNavigator::nextIndex(nav.selected, listCount())); });
  buttonNavigator.onPressAndContinuous(
      {front.previous}, [this] { moveSelectionTo(ButtonNavigator::previousIndex(nav.selected, listCount())); });
}

void TodayActivity::switchLanguage() {
  {
    RenderLock lock(*this);
    today::switchLanguage();
    resetStatuses();
  }
  requestUpdate();
}

void TodayActivity::openBible() {
  if (today::findFiles(&Jwpub::isBibleName).empty()) {
    setStatus(ROW_BIBLE, today::missingFileMessage(tr(STR_TODAY_NO_BIBLE)));
    return;
  }
  auto activity = makeUniqueNoThrow<BibleActivity>(renderer, mappedInput);
  if (!activity) {
    LOG_ERR("TODAY", "OOM: Bible (%u bytes)", static_cast<unsigned>(sizeof(BibleActivity)));
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) { requestUpdate(); });
}

void TodayActivity::openDated(const int index) {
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
    files =
        index == ROW_DAILY_TEXT
            ? today::findFiles([](std::string_view n) { return Jwpub::datedKindOf(n) == Jwpub::DatedKind::DailyText; })
            : today::findFiles(
                  [](std::string_view n) { return Jwpub::datedKindOf(n) == Jwpub::DatedKind::MeetingWorkbook; });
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
    setStatus(index, !anyFile                              ? today::missingFileMessage(noFile)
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

void TodayActivity::setStatus(const int index, std::string status) {
  {
    RenderLock lock(*this);
    statuses[index] = std::move(status);
    rows[index].subtitle = statuses[index].c_str();
  }
  requestUpdate();
}

void TodayActivity::onBackButton() { activityManager.goHome(HomeMenuItem::TODAY); }

const char* TodayActivity::headerTitle() const { return tr(STR_TODAY); }

void TodayActivity::buildLanguageTabs(UiScreen& screen) const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  fui::TabItem tabs[std::size(TEXT_LANGUAGES)];
  for (size_t i = 0; i < std::size(TEXT_LANGUAGES); ++i) {
    tabs[i].label = TEXT_LANGUAGES[i];
    tabs[i].value = static_cast<int16_t>(i);
    tabs[i].selected = static_cast<size_t>(today::language()) == i;
  }
  fui::TabBarProps props;
  props.tabs = tabs;
  props.count = std::size(TEXT_LANGUAGES);
  props.action = ACTION_LANGUAGE;
  props.inputMask = fui::InputTouch;
  // Matches the tabs of UiTabListActivity while its list has the focus.
  props.contentInset = fui::Insets{2, 0, 2, 0};
  props.divider = true;
  props.tabStyles.explicitlySet = true;
  props.tabStyles.normal.foreground = fui::Paint::solid(fui::Color::Black);
  if (metrics.tabPillFullSlot) {
    props.text = screen.theme().bodyText;
    props.tabInset = fui::Insets{4, 4, 7, 4};
    props.tabStyles.selected.background = fui::Paint::dither(fui::Color::DarkGray);
    props.tabStyles.selected.foreground = fui::Paint::solid(fui::Color::White);
    props.tabStyles.selected.radius = screen.theme().listRowRadius;
  } else {
    props.text = screen.theme().smallText;
    props.gap = static_cast<int16_t>(metrics.tabSpacing);
    props.tabInset = fui::Insets{2, 4, 0, 4};
    props.selectedUnderline = 2;
    props.tabStyles.selected.background = fui::Paint::dither(fui::Color::LightGray);
    props.tabStyles.selected.foreground = fui::Paint::solid(fui::Color::Black);
  }
  props.tabStyles.focused = props.tabStyles.active = props.tabStyles.selected;
  const int preferredHeight = mappedInput.hasTouch() ? TOUCH_TAB_BAR_HEIGHT : metrics.tabBarHeight;
  const int height = std::max<int>(preferredHeight, screen.target().lineHeight(props.text.font) + 10);
  fui::tabBar(screen.frame(), screen.takeTop(static_cast<int16_t>(height)), props);
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
}

void TodayActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
                  static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.buttonHintsHeight),
                  static_cast<int16_t>(safe.x)});
  buildLanguageTabs(screen);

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
