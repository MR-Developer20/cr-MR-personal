#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <string>

#include "activities/Activity.h"
#include "components/UiAppHost.h"
#include "util/ButtonNavigator.h"

// The Bible in Today: a grid of the 66 books in their two parts, then a grid of the chosen
// book's chapters. A chapter opens in the styled text viewer. The front buttons move through
// a grid by cell and the side buttons by row.
class BibleActivity final : public Activity, private UiAppHost {
 public:
  BibleActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  // A run of equal cells, `first` being the grid index of its top left one.
  struct Block {
    freeink::ui::Rect rect{};
    int first = 0;
    int count = 0;
  };

  int cellCount() const;
  int columns() const;
  int firstBlockCount() const;
  // The cell below (1) or above (-1) the selected one, across both blocks and around the ends.
  int indexInNextRow(int direction) const;
  void buildScreen(UiScreen& screen);
  void drawBlock(UiScreen& screen, const Block& block, int height, int selection) const;
  // Cells take taps here instead of as screen actions, which are limited to 24 a screen.
  int cellAt(int x, int y) const;
  void select(int index);
  void activate(int index);
  void back();
  void openChapter(uint8_t chapter);

  ButtonNavigator buttonNavigator;
  uint8_t book = 0;              // 0 while the books are shown, else 1-66
  std::atomic<int> selected{0};  // moved without the render lock, so presses are not missed while drawing
  std::string status;            // why the last chapter did not open
  // Written by the render task and read for taps, both under the render lock.
  std::array<Block, 2> blocks{};
  int cellHeight = 0;
};
