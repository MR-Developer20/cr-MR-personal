#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// What the keys of a keyboard do on the to-do screen, and the text being typed. It knows
// nothing of the list: the screen carries out the actions it returns.
namespace todo {

enum class Key : uint8_t {
  None,
  Character,
  Enter,
  Escape,
  Backspace,
  Delete,
  Left,
  Right,
  Up,
  Down,
  Home,
  End,
  PageUp,
  PageDown
};

// usage and mods as in a HID keyboard report; ch is the printable character or 0. A character
// typed with Ctrl, Alt or GUI held is a shortcut, not text: None.
Key keyFor(uint8_t usage, uint8_t mods, char ch);

// text without spaces at either end.
std::string_view trimmed(std::string_view text);

class Editor {
 public:
  enum class Mode : uint8_t { Browse, NewItem, EditItem };
  enum class Action : uint8_t {
    None,
    Redraw,        // the text, the cursor or the mode changed
    ListFull,      // a new item was asked for and there is no room
    Toggle,        // check or uncheck the selected item
    EditSelected,  // the screen calls beginEdit() with the selected item's text
    SelectPrevious,
    SelectNext,
    PagePrevious,
    PageNext,
    Save,  // text() is ready to be stored; the screen then calls beginNew() or close()
    Leave
  };

  // canAdd: the list has room for one more item.
  Action handle(Key key, char ch, bool canAdd);
  void beginNew();
  void beginEdit(std::string_view text);
  void close();

  Mode mode() const { return mode_; }
  bool editing() const { return mode_ != Mode::Browse; }
  // The typed text without spaces at either end.
  std::string_view text() const { return trimmed(text_); }
  // The typed text with a bar at the cursor.
  std::string display() const;

 private:
  Action browse(Key key, char ch, bool canAdd);
  Action edit(Key key, char ch);

  Mode mode_ = Mode::Browse;
  std::string text_;
  // Byte offset into text_, always at a character boundary.
  size_t cursor_ = 0;
};

}  // namespace todo
