#include "TodayActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <JwpubHtmlSplit.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "BibleActivity.h"
#include "LanguageTabs.h"
#include "MappedInputManager.h"
#include "TodayLibrary.h"
#include "TodayLibraryActivity.h"
#include "activities/ActivityManager.h"
#include "activities/reader/DictionaryDefinitionActivity.h"
#include "activities/reader/ReaderUtils.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {

constexpr int ROW_DAILY_TEXT = 0;
constexpr int ROW_MEETING = 1;
constexpr int ROW_WEEKEND = 2;
constexpr int ROW_BIBLE = 3;
constexpr int ROW_LIBRARY = 4;
// Below the viewer's limit for styled text; a study article takes two parts.
constexpr size_t PART_BYTES = 12 * 1024;

bool isDaily(std::string_view name) { return Jwpub::datedKindOf(name) == Jwpub::DatedKind::DailyText; }
bool isWorkbook(std::string_view name) { return Jwpub::datedKindOf(name) == Jwpub::DatedKind::MeetingWorkbook; }
bool isStudyEdition(std::string_view name) { return Jwpub::datedKindOf(name) == Jwpub::DatedKind::Watchtower; }

// What differs between the three dated rows.
struct DatedRow {
  bool (*matches)(std::string_view name);
  jwlib::Slot slot;
  StrId hint;
};
constexpr DatedRow DATED_ROWS[] = {
    {isDaily, jwlib::Slot::DailyCurrent, StrId::STR_TODAY_DAILY_TEXT_HINT},
    {isWorkbook, jwlib::Slot::MidweekCurrent, StrId::STR_TODAY_MEETING_HINT},
    {isStudyEdition, jwlib::Slot::WeekendCurrent, StrId::STR_TODAY_WEEKEND_HINT},
};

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
  rows[ROW_WEEKEND].label = tr(STR_TODAY_WEEKEND);
  rows[ROW_BIBLE].label = tr(STR_TODAY_BIBLE);
  rows[ROW_LIBRARY].label = tr(STR_TODAY_LIBRARY);
  for (size_t i = 0; i < rows.size(); ++i) {
    rows[i].actionValue = static_cast<int16_t>(i);
  }
  resetStatuses();
  nav.selected = 0;
}

void TodayActivity::resetStatuses() {
  const bool clockSet = today::localDateToday() != 0;
  for (int i = ROW_DAILY_TEXT; i <= ROW_WEEKEND; ++i) {
    statuses[i] = clockSet ? I18N.get(DATED_ROWS[i].hint) : tr(STR_TODAY_CLOCK_NOT_SET);
  }
  statuses[ROW_BIBLE] = tr(STR_TODAY_BIBLE_HINT);
  statuses[ROW_LIBRARY] = tr(STR_TODAY_LIBRARY_HINT);
  for (size_t i = 0; i < rows.size(); ++i) {
    rows[i].subtitle = statuses[i].c_str();
  }
}

void TodayActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount()) return;
  nav.selected = index;
  app.clearTapFlash();
  if (index == ROW_BIBLE) {
    openBible();
  } else if (index == ROW_LIBRARY) {
    openLibrary(jwlib::Slot::DailyCurrent);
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

void TodayActivity::openLibrary(const jwlib::Slot selected) {
  auto activity = makeUniqueNoThrow<TodayLibraryActivity>(renderer, mappedInput, selected);
  if (!activity) {
    LOG_ERR("TODAY", "OOM: Library (%u bytes)", static_cast<unsigned>(sizeof(TodayLibraryActivity)));
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) {
    // The language can have changed there, and the files.
    {
      RenderLock lock(*this);
      resetStatuses();
    }
    requestUpdate();
  });
}

void TodayActivity::offerLibrary(const int index, const jwlib::Slot slot) {
  auto activity = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, rows[index].label, statuses[index],
                                                          tr(STR_BACK), tr(STR_TODAY_GO_TO_LIBRARY));
  if (!activity) {
    LOG_ERR("TODAY", "OOM: Library offer");
    return;
  }
  startActivityForResult(std::move(activity), [this, slot](const ActivityResult& result) {
    if (!result.isCancelled) openLibrary(slot);
    requestUpdate();
  });
}

void TodayActivity::openDated(const int index, const int part, const bool atEnd) {
  const uint32_t date = today::localDateToday();
  if (date == 0) {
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
    files = today::findFiles(DATED_ROWS[index].matches);
    anyFile = !files.empty();
    orderCandidates(files, date);
    Jwpub::DatedEntry upcoming;
    bool readFailed = false;
    for (const auto& path : files) {
      Jwpub book(path, "/.crosspoint");
      Jwpub::DatedEntry candidate;
      const Jwpub::DatedResult r = book.findDatedEntry(date, candidate);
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
    LOG_INF("TODAY", "No entry for %lu in %zu file(s)", static_cast<unsigned long>(date), files.size());
    const StrId noFile = index == ROW_DAILY_TEXT ? StrId::STR_TODAY_NO_ES_FILE
                         : index == ROW_MEETING  ? StrId::STR_TODAY_NO_MWB_FILE
                                                 : StrId::STR_TODAY_NO_W_FILE;
    setStatus(index, !anyFile                              ? today::missingFileMessage(I18N.get(noFile))
                     : result == Jwpub::DatedResult::Error ? tr(STR_TODAY_UNREADABLE)
                                                           : tr(STR_TODAY_NO_ENTRY));
    offerLibrary(index, DATED_ROWS[index].slot);
    return;
  }
  setStatus(index, I18N.get(DATED_ROWS[index].hint));

  std::string text;
  const int parts = jwpub::htmlPart(entry.html, PART_BYTES, part, text);
  std::string().swap(entry.html);
  if (result == Jwpub::DatedResult::Upcoming && part == 0) {
    // Pasted into markup as is: the string must not contain '<' or '&'.
    text.insert(0, std::string("<p><em>") + tr(STR_TODAY_UPCOMING) + "</em></p>");
  }
  std::string title = rows[index].label;
  if (parts > 1) {
    char counter[16];
    snprintf(counter, sizeof(counter), " (%d/%d)", part + 1, parts);
    title += counter;
  }
  auto viewer = makeUniqueNoThrow<DictionaryDefinitionActivity>(renderer, mappedInput, std::move(title),
                                                                std::move(text), /*htmlDefinition=*/true);
  if (!viewer) {
    LOG_ERR("TODAY", "OOM: entry viewer");
    return;
  }
  viewer->setParts(part > 0, part + 1 < parts, atEnd);
  startActivityForResult(std::move(viewer), [this, index, part](const ActivityResult& result) {
    if (const auto* turn = std::get_if<PageResult>(&result.data)) {
      // Read again rather than holding the other parts while this one is laid out.
      const bool back = turn->page == DictionaryDefinitionActivity::PREVIOUS_PART;
      openDated(index, back ? part - 1 : part + 1, back);
      return;
    }
    requestUpdate();
  });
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

void TodayActivity::buildScreen(UiScreen& screen) {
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
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  // Status lines name the missing file; let them wrap instead of being cut.
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 2;
  syncListViewport(screen, props);
  screen.list(props);
}
