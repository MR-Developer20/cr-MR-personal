#include "BibleActivity.h"

#include <BibleBooks.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Jwpub.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>

#include "MappedInputManager.h"
#include "TodayLibrary.h"
#include "activities/reader/DictionaryDefinitionActivity.h"
#include "activities/reader/ReaderUtils.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {

constexpr int CELL_GAP = 4;
constexpr int MAX_CELL_HEIGHT = 56;
// Six columns fit the short book names. Psalms needs more to keep 150 chapters on one screen.
constexpr int COLUMNS = 6;
constexpr int COLUMNS_MANY = 10;
constexpr int MANY_CHAPTERS = 66;

int rowsFor(const int count, const int columns) { return (count + columns - 1) / columns; }

}  // namespace

BibleActivity::BibleActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : Activity("Bible", renderer, mappedInput), UiAppHost(renderer) {}

void BibleActivity::onEnter() {
  Activity::onEnter();
  resetUi();
  app.setScreen([](UiScreen& screen, void* user) { static_cast<BibleActivity*>(user)->buildScreen(screen); }, this);
  requestUpdate();
}

int BibleActivity::cellCount() const { return book == 0 ? bible::BOOK_COUNT : bible::chapterCount(book); }

int BibleActivity::columns() const { return cellCount() > MANY_CHAPTERS ? COLUMNS_MANY : COLUMNS; }

int BibleActivity::firstBlockCount() const { return book == 0 ? int{bible::HEBREW_BOOK_COUNT} : cellCount(); }

int BibleActivity::indexInNextRow(const int direction) const {
  const int cols = columns();
  const int upper = firstBlockCount();
  const int upperRows = rowsFor(upper, cols);
  const int rows = upperRows + rowsFor(cellCount() - upper, cols);
  const int index = selected;
  const bool inUpper = index < upper;
  const int inBlock = inUpper ? index : index - upper;
  const int row = ((inUpper ? 0 : upperRows) + inBlock / cols + direction + rows) % rows;
  // A row shorter than the column ends on its last cell.
  const int column = inBlock % cols;
  if (row < upperRows) return std::min(row * cols + column, upper - 1);
  return std::min(upper + (row - upperRows) * cols + column, cellCount() - 1);
}

void BibleActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    back();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    activate(selected);
    return;
  }
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    const int index = cellAt(x, y);
    if (index >= 0) activate(index);
    return;
  }

  const auto front = ReaderUtils::getFrontPageTurnButtons(mappedInput);
  const int count = cellCount();
  // The front buttons step through the cells, the side buttons through the rows.
  buttonNavigator.onPressAndContinuous({front.next},
                                       [&] { select(ButtonNavigator::nextIndex(selected.load(), count)); });
  buttonNavigator.onPressAndContinuous({front.previous},
                                       [&] { select(ButtonNavigator::previousIndex(selected.load(), count)); });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Down}, [&] { select(indexInNextRow(1)); });
  buttonNavigator.onPressAndContinuous({MappedInputManager::Button::Up}, [&] { select(indexInNextRow(-1)); });
}

void BibleActivity::select(const int index) {
  selected = index;
  if (!status.empty()) {
    RenderLock lock(*this);
    status.clear();
  }
  requestUpdate();
}

void BibleActivity::back() {
  if (book == 0) {
    finish();
    return;
  }
  {
    RenderLock lock(*this);
    selected = book - 1;
    book = 0;
    status.clear();
  }
  requestUpdate();
}

void BibleActivity::activate(const int index) {
  if (book != 0) {
    selected = index;
    openChapter(static_cast<uint8_t>(index + 1));
    return;
  }
  {
    RenderLock lock(*this);
    book = static_cast<uint8_t>(index + 1);
    selected = 0;
    status.clear();
  }
  requestUpdate();
}

void BibleActivity::openChapter(const uint8_t chapter) {
  std::string html;
  std::string problem;
  {
    // The render task must not draw while the framebuffer is lent out.
    RenderLock lock(*this);
    const auto files = today::findFiles(&Jwpub::isBibleName);
    if (files.empty()) {
      problem = today::missingFileMessage(tr(STR_TODAY_NO_BIBLE));
    } else {
      Jwpub publication(files.front(), "/.crosspoint");
      GUI.drawPopup(renderer, publication.isBibleReady() ? tr(STR_LOADING_POPUP) : tr(STR_TODAY_PREPARING_BIBLE));
      GfxRenderer::FrameBufferLoan loan(renderer);
      if (!publication.readBibleChapter(book, chapter, html)) problem = tr(STR_TODAY_UNREADABLE);
    }
    status = problem;
  }
  if (!problem.empty()) {
    requestUpdate();
    return;
  }

  const std::string title = std::string(bible::bookName(today::language(), book).name) + " " + std::to_string(chapter);
  auto viewer = makeUniqueNoThrow<DictionaryDefinitionActivity>(renderer, mappedInput, title, std::move(html),
                                                                /*htmlDefinition=*/true);
  if (!viewer) {
    LOG_ERR("TODAY", "OOM: chapter viewer (%u bytes)", static_cast<unsigned>(sizeof(DictionaryDefinitionActivity)));
    requestUpdate();
    return;
  }
  startActivityForResult(std::move(viewer), [this](const ActivityResult&) { requestUpdate(); });
}

int BibleActivity::cellAt(const int x, const int y) const {
  RenderLock lock;
  const int cols = columns();
  for (const Block& block : blocks) {
    if (block.count == 0 || !block.rect.contains(static_cast<int16_t>(x), static_cast<int16_t>(y))) continue;
    const int column = (x - block.rect.x) * cols / block.rect.width;
    const int row = (y - block.rect.y) / (cellHeight + CELL_GAP);
    const int index = row * cols + column;
    if (index < block.count) return block.first + index;
  }
  return -1;
}

void BibleActivity::drawBlock(UiScreen& screen, const Block& block, const int height, const int selection) const {
  const int cols = columns();
  const int width = (block.rect.width - CELL_GAP * (cols - 1)) / cols;
  fui::ButtonProps cell;
  cell.text = screen.theme().smallText;
  cell.styles = fui::tileGridStyles(6);
  cell.styles.normal.borderWidth = 1;
  cell.padding = fui::Insets{0, 0, 0, 0};
  char number[4];
  for (int i = 0; i < block.count; ++i) {
    const int index = block.first + i;
    if (book == 0) {
      cell.label = bible::bookName(today::language(), static_cast<uint8_t>(index + 1)).shortName;
    } else {
      snprintf(number, sizeof(number), "%u", static_cast<unsigned>(static_cast<uint8_t>(index + 1)));
      cell.label = number;
    }
    cell.state = index == selection ? fui::StateSelected : fui::StateNormal;
    fui::button(screen.frame(),
                fui::Rect{static_cast<int16_t>(block.rect.x + (i % cols) * (width + CELL_GAP)),
                          static_cast<int16_t>(block.rect.y + (i / cols) * (height + CELL_GAP)),
                          static_cast<int16_t>(width), static_cast<int16_t>(height)},
                cell);
  }
}

void BibleActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
                  static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width) + metrics.contentSidePadding),
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.verticalSpacing),
                  static_cast<int16_t>(safe.x + metrics.contentSidePadding)});
  const int selection = selected;  // may move while this draws
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));

  // One line above the grid: a problem, or the full name behind the selected short one.
  const auto language = today::language();
  fui::TextStyle text = screen.theme().smallText;
  const int16_t lineHeight = screen.target().lineHeight(text.font);
  const char* line = status.empty() ? nullptr : status.c_str();
  if (!line && book == 0) line = bible::bookName(language, static_cast<uint8_t>(selection + 1)).name;
  const fui::TextStyle lineText = status.empty() ? screen.theme().bodyText : text;
  const fui::Rect lineRect = screen.takeTop(screen.target().lineHeight(lineText.font), 2 * CELL_GAP);
  if (line) screen.target().text(lineRect, line, lineText);

  const int cols = columns();
  blocks[0] = {.first = 0, .count = firstBlockCount()};
  blocks[1] = {.first = blocks[0].count, .count = cellCount() - blocks[0].count};
  const int rows = rowsFor(blocks[0].count, cols) + rowsFor(blocks[1].count, cols);
  const int headings = book == 0 ? 2 * (lineHeight + CELL_GAP) : 0;
  cellHeight = std::min(MAX_CELL_HEIGHT, (screen.body().height - headings) / rows - CELL_GAP);
  for (Block& block : blocks) {
    if (block.count == 0) continue;
    if (book == 0) {
      screen.target().text(screen.takeTop(lineHeight, CELL_GAP),
                           bible::partName(language, static_cast<uint8_t>(block.first + 1)), text);
    }
    block.rect = screen.takeTop(static_cast<int16_t>(rowsFor(block.count, cols) * (cellHeight + CELL_GAP)));
    drawBlock(screen, block, cellHeight, selection);
  }
}

void BibleActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                 book == 0 ? tr(STR_TODAY_BIBLE) : bible::bookName(today::language(), book).name);
  renderUi();
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_LEFT), tr(STR_DIR_RIGHT));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
