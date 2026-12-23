#pragma once

#include <FreeInkUI.h>

#include <cstddef>
#include <cstdint>

namespace freeink {
namespace ui {
class DisplayTarget;
}
}  // namespace freeink

namespace inkdeck {

class Editor;
class NameField;
class Timer;

// Every InkDeck screen, drawn into any FreeInkUI DrawTarget: the panel's
// framebuffer on the device, a plain buffer in the host tests.
namespace views {

using freeink::ui::DrawTarget;

// Font slots bound by installFonts().
enum Font : freeink::ui::FontId { Small = 0, Body = 1, Title = 2, Text = 3, TextBold = 4, Digits = 5 };

void installFonts(freeink::ui::DisplayTarget& target);

struct Screen {
  int16_t width;
  int16_t height;
};

// Labels for the four front buttons: Back, Confirm, Left, Right (bottom to top).
struct Hints {
  const char* labels[4];
};

struct MenuItem {
  const char* title;
  const char* detail;  // may be nullptr
};

// Title, an optional status line, a scrolling list and the button hints.
void drawMenu(DrawTarget& t, Screen s, const char* title, const char* status, const MenuItem* items, size_t count,
              size_t selected, const Hints& hints);

// A title and a few lines of text.
void drawMessage(DrawTarget& t, Screen s, const char* title, const char* body, const Hints& hints);

void drawTimer(DrawTarget& t, Screen s, const Timer& timer, uint32_t nowMs);
void drawTimerFinished(DrawTarget& t, Screen s, const Timer& timer);

// The Writer's note list. Row 0 is "New note".
void drawNoteList(DrawTarget& t, Screen s, const char* title, const char* const* names, size_t count, size_t selected,
                  const char* footer);

// Typing a note or folder name. `status` is a line under the field.
void drawNameEntry(DrawTarget& t, Screen s, const char* title, const NameField& field, const char* status,
                   const Hints& hints);

// The editor page. `status`, when set, replaces the stats line.
struct EditorChrome {
  const char* fileName;
  const char* status;
};
void drawEditor(DrawTarget& t, Screen s, const Editor& editor, const EditorChrome& chrome);
// Columns and rows that fit the editor page on this screen.
void editorGeometry(Screen s, uint16_t& cols, uint16_t& rows);

void drawSleep(DrawTarget& t, Screen s);

}  // namespace views
}  // namespace inkdeck
