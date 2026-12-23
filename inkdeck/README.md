# InkDeck

InkDeck is the second firmware of the dual-OS setup on the Xteink X4 (and X3).
CrossPoint lives in one app slot and InkDeck in the other. InkDeck is small on
purpose: it starts on an app switcher and has two apps.

- **Write**: a distraction-free Markdown editor. Notes are plain `.md` files in
  `/InkDeck/` on the SD card, or in folders directly inside it.
- **Timer**: a countdown timer (1 to 90 minutes) and a stopwatch.

## Using it

Every screen is landscape: hold the device sideways with the front buttons on
the right. From the bottom, they are Back, Confirm, Left and Right. Except in
the note list and the editor, labels next to them say what each does.

| Screen | Buttons |
| --- | --- |
| Home | Right (top) or side Up moves up, Left or side Down moves down, Confirm opens |
| Timer | Confirm start/pause, Back reset, then home. While stopped: Left/Right set the minutes (1-minute steps up to 10, then 5; the labels show the step), side Up/Down switch timer or stopwatch |
| Notes | as on Home, Confirm open, hold Confirm for options, Back leaves the folder, then home |
| Options, Move to | as on Home, Confirm select, Back to the notes |
| Delete, name | Confirm delete or save, Back to the notes |
| Editor | side Up/Down page, Back saves and closes |

Power sleeps the device from any screen (a running timer stops). Without an
SD card InkDeck only shows a message; the switch to CrossPoint still works. With no input
for 10 minutes and no timer running, InkDeck sleeps by itself.

### Managing notes

Hold **Confirm** on a note or folder (or press Tab on the keyboard) for its
options:

- **Rename** needs the Bluetooth keyboard to type the name. Names have at most
  100 characters and cannot contain `\ / : * ? " < > |`.
- **New folder** is in the options of the main list, also on **New note**. It
  needs the keyboard too.
- **Move** puts a note in another folder, or back in `/InkDeck/` itself. It is
  there once you have a folder.
- **Delete** asks first. A deleted note is gone for good. A folder must be
  empty, also of files that InkDeck does not show, such as those a computer
  leaves behind.

Folders go one level deep: a folder inside a folder is not shown. A rename or
move never replaces another note.

### Writing

Typing needs a Bluetooth keyboard. Pair it once from **Home > Keyboard**: put
the keyboard in pairing mode, choose **Search for keyboards**, then choose the
keyboard. If it shows a code, type the code on the keyboard and press Enter.
Later it reconnects by itself when you open Write. Without a keyboard, notes
open read only.

The editor shows only the text, in a monospaced font. Markdown stays plain text:
markers such as `#`, `-`, `>`, `*` and `` ` `` are drawn in gray, and headings
are bold. Notes save by themselves 3 seconds after you stop typing, and when you
close them or the device sleeps.

| Keys | Action |
| --- | --- |
| Arrows, Home/End, Page Up/Down | Move |
| Enter in a list or quote | Continues it; Enter on an empty item ends it |
| Ctrl/Cmd+S | Save now |
| Ctrl/Cmd+D | Focus mode on or off: dims every paragraph but the current one |
| Ctrl/Cmd+W | Show or hide the file name and word count |
| Shift with a key that moves | Select |
| Ctrl/Cmd+A | Select all |
| Ctrl/Cmd+C, X, V | Copy, cut, paste; also from one note to another, up to 8 KB, until the device sleeps |
| Ctrl/Cmd+B, Ctrl/Cmd+I | Bold, italic (puts `**` or `*` around the text): the selection, or what you type next; again to undo or step out |
| Ctrl/Cmd+1, 2, 3 | Heading of that level; again, or Ctrl/Cmd+0, for a plain line |
| Esc | Save and close |
| Ctrl/Cmd+N (in the note list) | New note |

New notes are named `Note 1.md`, `Note 2.md` and so on, in the open folder. A
note can hold up to 64 KB (about 10,000 words). The keyboard map is US QWERTY
and types ASCII. Notes with Western European accents (Latin-1) display
correctly; other scripts do not. The note list shows up to 200 notes and 50
folders.

### Switching to CrossPoint

Choose **CrossPoint** on the Home screen, or hold **Up** while pressing
**Power** to turn the device on, then confirm with **Switch**. From CrossPoint, use **Settings > Switch OS**
or the same Up + Power chord to come back.

## Building

```sh
cd inkdeck
pio run -e default -t upload   # development build, flashes the connected device
```

`make -C tools inkdeck` (from the repo root) builds the release image into
`dist/inkdeck-<version>-ota1.bin`. Like CrossPoint's image, it can be written to
either slot; the on-device SD updater always writes the slot that is not
running.

The app logic and screens are in `lib/InkDeck/` and need no hardware, so the
host tests in `test/inkdeck/` cover them. Set `INKDECK_PREVIEW_DIR` when running
`InkDeckTest` to write a PBM image of every screen.

Memory: the note buffer is a fixed 64 KB array (`TextBuffer`), the only large
allocation; the clipboard is a fixed 8 KB (`Editor`). Layout is recomputed from
the whole text on every key press instead of being cached; this has not been
timed on the device yet.

The fonts in `lib/InkDeck/src/fonts/` are bitmaps generated from IBM Plex Mono
(SIL Open Font License, see `licenses/`) by `tools/gen_fonts.sh`.
