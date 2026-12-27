#include "LanguageTabs.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <iterator>

#include "MappedInputManager.h"
#include "TodayLibrary.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace today {
namespace {

constexpr int TOUCH_TAB_BAR_HEIGHT = 50;
// Indexed by bible::Language. In the languages themselves, so not translated.
constexpr const char* TEXT_LANGUAGES[] = {"English", "Español"};

}  // namespace

void buildLanguageTabs(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const MappedInputManager& mappedInput,
                       const fui::ActionId action) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  fui::TabItem tabs[std::size(TEXT_LANGUAGES)];
  for (size_t i = 0; i < std::size(TEXT_LANGUAGES); ++i) {
    tabs[i].label = TEXT_LANGUAGES[i];
    tabs[i].value = static_cast<int16_t>(i);
    tabs[i].selected = static_cast<size_t>(language()) == i;
  }
  fui::TabBarProps props;
  props.tabs = tabs;
  props.count = std::size(TEXT_LANGUAGES);
  props.action = action;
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

}  // namespace today
