# InkDeck

InkDeck is the second firmware of the dual-OS setup on the Xteink X4 (and X3):
CrossPoint lives in one app slot and InkDeck in the other. It is the Markdown
writing firmware from [Free-Ink/inkdeck](https://github.com/Free-Ink/inkdeck),
plus a way to switch to CrossPoint. For how to write, manage files and pair a
keyboard, see [its README](https://github.com/Free-Ink/inkdeck#using-it).

## Switching to CrossPoint

- Press **Back** in the file browser to open the menu, and choose **Switch to
  CrossPoint**.
- Or hold **Up** while pressing **Power** to turn the device on.

Both ask first; **Confirm** switches. From CrossPoint, use **Settings > Switch
OS** or the same Up + Power chord to come back.

## Good to know

- To leave a folder, open `..`; **Back** always opens the menu.
- Hold **Power** for 1.5 seconds to sleep. InkDeck does not sleep by itself.
- Notes save with Ctrl/Cmd+S or **Confirm**, and on sleep; there is no other
  autosave.
- Files of 16 KB or more are not opened: the editor holds less than that, and
  saving would cut off the rest.

## How it is built

| Path | Content |
| --- | --- |
| `upstream/` | Submodule: Free-Ink's repository, unchanged |
| `patches/dual-os.patch` | The menu entry, the switch screen, and the sleep and start-up hooks |
| `patches/keep-notes.patch` | Two guards against losing text: files that do not fit are not opened, and sleep also saves from the "Unsaved changes" question |
| `src/` | This repository's own code: slot switching, the button chord, battery power-off |
| `scripts/prepare_source.py` | Runs before each build and puts the three together in `.generated/src/` |

Free-Ink's repository has no license file, so its code is referenced here and
not copied.

```sh
git submodule update --init --recursive
cd inkdeck
pio run -e default -t upload   # development build, flashes the connected device
```

`make -C tools inkdeck` (from the repo root) builds the release image into
`dist/inkdeck-<version>-ota1.bin`. Like CrossPoint's image, it can be written to
either slot; CrossPoint's updater always writes the slot that is not running.

### Updating to a newer upstream version

Check out the new commit in `upstream/`, raise `version` in `platformio.ini` and
build. If a patch no longer applies, the build stops. Redo that change directly
in `upstream/src`, then, from `inkdeck/`:

```sh
git -C upstream diff > patches/dual-os.patch   # or the patch you are redoing
git -C upstream checkout -- src
```

The patches apply in name order, so redo `keep-notes.patch` on top of
`dual-os.patch`.
