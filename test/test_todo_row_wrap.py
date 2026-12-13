"""Run with python3 test/test_todo_row_wrap.py (requires a host C++ compiler)."""

from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
# Compile the production helper without the activity's hardware dependencies.
source = (ROOT / "src/activities/todo/TodoListActivity.cpp").read_text()
helper = source.split("void wrapItemLabels(", 1)[1]
helper = "void wrapItemLabels(" + helper.split("\n}  // namespace", 1)[0]
harness = r"""
#include <components/lists/list.h>
#include <cassert>
#include <cstring>
namespace fui = freeink::ui;

// Every byte is 10 px wide and every line 20 px high.
struct FixedTarget : fui::DrawTarget {
  fui::Size measureText(fui::FontId, const char* text, fui::TextStyle) const override {
    return {static_cast<int16_t>(std::strlen(text) * 10), 20};
  }
  int16_t lineHeight(fui::FontId) const override { return 20; }
  void fill(fui::Rect, fui::Paint, uint8_t, uint8_t) override {}
  void stroke(fui::Rect, fui::Paint, uint8_t, uint8_t, uint8_t) override {}
  void line(fui::Point, fui::Point, uint8_t, fui::Paint) override {}
  void triangle(fui::Point, fui::Point, fui::Point, fui::Paint) override {}
  void text(fui::Rect, const char*, fui::TextStyle) override {}
  void bitmap(fui::Rect, fui::BitmapRef, fui::BitmapMode, fui::Paint, fui::Rotation) override {}
};

""" + helper + r"""

int main() {
  FixedTarget target;
  fui::ListProps props;
  // Keep in step with the checkbox size set in UiListActivity::syncListViewport.
  props.toggleCheckbox = true;
  props.toggleWidth = 28;
  props.toggleHeight = 28;
  wrapItemLabels(props, fui::TextStyle{});

  fui::ListItem item;
  item.toggle = true;
  constexpr int16_t WIDTH = 300;

  item.label = "Buy milk";
  const auto shortRow = fui::measureListRow(target, nullptr, WIDTH, props, item);
  assert(shortRow.labelLines == 1);

  // The text runs up to the checkbox: 300 - 2 * 8 padding - 28 checkbox - 10 gap.
  item.label = "Call the plumber about the kitchen sink";
  const auto twoLineRow = fui::measureListRow(target, nullptr, WIDTH, props, item);
  assert(twoLineRow.labelWidth == 246);
  assert(twoLineRow.labelLines == 2);
  assert(twoLineRow.height == shortRow.height + 20);

  // Longer text stays on two lines and ends in an ellipsis.
  item.label =
      "Pick up the dry cleaning on the way home and remember the receipt that is in the top drawer of the desk";
  const auto longRow = fui::measureListRow(target, nullptr, WIDTH, props, item);
  assert(longRow.labelLines == 2);
  assert(longRow.height == twoLineRow.height);
  bool ellipsis = false;
  fui::layoutText(target, fui::Rect{0, 0, longRow.labelWidth, 40}, item.label, props.labelText,
                  [&](const char* line, fui::Rect) { ellipsis = std::strstr(line, fui::TEXT_ELLIPSIS) != nullptr; });
  assert(ellipsis);
}
"""
with tempfile.TemporaryDirectory() as directory:
    cpp = Path(directory) / "todo_row_wrap.cpp"
    executable = Path(directory) / "todo_row_wrap"
    cpp.write_text("#include <initializer_list>\n" + harness)
    subprocess.run([
        "c++", "-std=c++17", "-I",
        str(ROOT / "freeink-sdk/libs/ui/FreeInkUI/include"),
        str(ROOT / "freeink-sdk/libs/ui/FreeInkUI/src/FreeInkUI.cpp"),
        str(cpp), "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True)
print("To-do row wrap checks passed")
