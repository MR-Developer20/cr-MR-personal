#include <gtest/gtest.h>

#include <string>

#include "HomeMenuLayout.h"

namespace {

std::string format(const home_menu::Order& order) {
  char text[home_menu::COUNT + 1];
  home_menu::formatOrder(order, text);
  return text;
}

std::string parsed(const char* text) {
  home_menu::Order order{};
  home_menu::parseOrder(text, order);
  return format(order);
}

}  // namespace

TEST(HomeMenuLayout, MissingOrEmptyGivesDefault) {
  EXPECT_EQ(parsed(nullptr), "0123456");
  EXPECT_EQ(parsed(""), "0123456");
}

TEST(HomeMenuLayout, RoundTripsAStoredOrder) { EXPECT_EQ(parsed("6543210"), "6543210"); }

TEST(HomeMenuLayout, DropsUnknownAndRepeatedIds) { EXPECT_EQ(parsed("5x59a1"), "5102346"); }

TEST(HomeMenuLayout, AppendsEntriesMissingFromAnOlderSave) {
  // A shorter stored order keeps its entries and gets the missing ids appended.
  EXPECT_EQ(parsed("43210"), "4321056");
}

TEST(HomeMenuLayout, DetectsDefaultOrder) {
  home_menu::Order order{};
  home_menu::defaultOrder(order);
  EXPECT_TRUE(home_menu::isDefaultOrder(order));
  home_menu::moveEntry(order, 0, 1);
  EXPECT_FALSE(home_menu::isDefaultOrder(order));
}

TEST(HomeMenuLayout, MovesOneStepAndStopsAtTheEnds) {
  home_menu::Order order{};
  home_menu::defaultOrder(order);
  EXPECT_EQ(home_menu::moveEntry(order, 5, -1), 4);
  EXPECT_EQ(format(order), "0123546");
  EXPECT_EQ(home_menu::moveEntry(order, 0, -1), 0);
  EXPECT_EQ(home_menu::moveEntry(order, home_menu::COUNT - 1, 1), home_menu::COUNT - 1);
  EXPECT_EQ(format(order), "0123546");
}

TEST(HomeMenuLayout, SettingsCanNeverBeHidden) {
  EXPECT_FALSE(home_menu::canHide(home_menu::ENTRY_SETTINGS));
  EXPECT_TRUE(home_menu::canHide(home_menu::ENTRY_TODAY));
  EXPECT_EQ(home_menu::sanitizeHidden(0xFF), 0x3F);
  EXPECT_EQ(home_menu::sanitizeHidden(1u << home_menu::ENTRY_TODAY), 1u << home_menu::ENTRY_TODAY);
}
