# To-do list and phone sync over Bluetooth

The **To-do** screen on Home shows a checklist stored on the SD card at `/.crosspoint/todo.json`.
Items can be checked, unchecked and edited on the device, and added with a Bluetooth keyboard. A short click of the power button on this screen
exchanges the list with a companion app over Bluetooth Low Energy (BLE). The sync status is shown
above the first item. Holding the power button still puts the device to sleep. The click's global
action still runs too: with **Settings → Controls → Power button → Short click** set to **Refresh
Screen**, the screen also refreshes. The list cannot be synced when the click never reaches the
screen: Short click set to **Sleep**, Paper Mono with Short click on Ignore or Sleep, and boards
where Confirm and power share one key.

The phone app owns the list and its order. The device can flip the done state, change an item's text
and add items at the end. It sends those changes to the phone, and then takes the phone's full list
as the new truth. Only the phone deletes and orders items.

## Roles

The firmware's BLE stack is built as a central only (no peripheral or advertising role), so the
roles are the reverse of a typical accessory:

- **Phone app: GATT peripheral (server).** While the app is open it advertises the to-do service
  UUID and serves the characteristics below.
- **Device: GATT central (client).** When the user clicks the power button, it scans for 15
  seconds, connects to the first connectable device that advertises the service, writes, reads,
  and disconnects. The radio is off again when the sync ends.

A Bluetooth keyboard in use on the To-do screen is disconnected for the sync and connects again after
it. Sync is refused while the Bluetooth radio is still stopping, and when free memory is low. Leaving the screen cancels a sync, and the next screen waits until the sync has ended.

## GATT service

| Name    | UUID                                   | Properties  | Value                                   |
| ------- | -------------------------------------- | ----------- | --------------------------------------- |
| Service | `ca2a3609-1492-4843-afbe-645c70fa834c` | primary     |                                         |
| Changes | `39707df4-3491-4935-a4c6-8353e8f91015` | write       | one changes message, up to 512 bytes    |
| Cursor  | `db5882ea-19ac-41b2-8c00-155fb294f1f2` | write       | 4 bytes, little-endian unsigned offset  |
| Chunk   | `7dca6923-ef4b-4cb0-9509-68623ddb079a` | read        | up to 512 bytes of the snapshot         |
| Edits   | `65599ddc-2ed6-4fe9-b811-999f51102249` | write       | one edits message, up to 512 bytes (optional) |
| Time    | `9ba5f1d9-0234-4cf7-8f42-fecddb570ca3` | read        | 8 bytes, little-endian signed UTC epoch seconds (optional) |

The device writes with response and does not change the MTU (it stays at 23), so values longer than
20 bytes arrive as long (prepared) writes, and reads longer than 22 bytes use read blob requests.
The phone must accept writes and serve reads at an offset. On iOS this means honouring
`request.offset` in `peripheralManager(_:didReceiveRead:)` and assembling the offsets of the
requests passed to `peripheralManager(_:didReceiveWrite:)`.

Two read details matter:

- A read's `request.offset` counts from the start of the current chunk (at most 512 bytes), not
  from the start of the snapshot. The snapshot position is the one set through **Cursor**.
- A read at an offset equal to the chunk's length must succeed with an empty value, not fail with
  an invalid-offset error. A long read can ask for it when the chunk's length is a multiple of the
  read size.

## Sync sequence

1. The device connects and discovers the service and characteristics. If the phone serves
   **Time**, the device reads it and moves its clock forward to the phone's time. The time is ignored when it is
   earlier than the device's clock, outside 2025-2100, or more than a year past the last time the
   device saw. A phone whose clock is set ahead moves the device's clock ahead for good. The X4 has no
   clock chip and its sleep turns the battery off, so this is how it learns today's date for the
   **Today** screen. A phone app without **Time** still syncs; the clock is left alone.
2. If items were added or edited on the device and the phone serves **Edits**, the device writes each
   edits message to it. The phone applies each one at once, or refuses the write.
3. For each changes message (zero or more), the device writes it to **Changes**. The phone applies
   each one at once.
4. The device writes offset `0` to **Cursor**. The phone builds a fresh snapshot of its whole list,
   after the changes in steps 2 and 3, and keeps it fixed for the rest of this connection.
5. The device reads **Chunk**. The phone returns the snapshot bytes from the cursor offset, at most
   512 of them.
6. While the chunk was a full 512 bytes and the `END` line has not arrived, the device writes the
   next offset (previous offset plus the bytes received) to **Cursor** and reads again.
7. The device checks the snapshot and disconnects, then replaces its list with it and saves it.

With a phone app that has no **Edits**, the device keeps its own new items (after the phone's) and
its own edited texts, says so in the sync status, and offers them again at the next sync. If the list
is then over 50 items, the last items of the phone are left out on the device. An edited item that the
phone no longer has is dropped.

If anything fails, the device keeps its own list and unsynced checkmarks, and the next sync sends
them again. Changes are idempotent, so sending them twice is harmless.

## Text formats

All text is UTF-8. Lines end with `\n`; a `\r` before it is ignored. Fields are separated by a
single tab. The first line of every message is the header `CPTODO 1`. A device that receives a
header with a different version number shows a sync failure without changing its list.

### Item ids

1 to 16 bytes of `A-Z`, `a-z`, `0-9`, `_` or `-`. The phone keeps them stable. The side that adds an
item assigns its id; the device uses 16 random lower-case hexadecimal digits.

### Edits message (device to phone)

```
CPTODO 1
N\t<id>\t<state>\t<text>
E\t<id>\t<text>
```

- `N` is an item added on the device. The phone adds it at the end of its list under this id. If it
  already has the id (an earlier sync failed after this step), it sets the text and the state instead and does
  not add a second item.
- `E` is a new text for an item. The phone ignores it if it no longer has the item. The device's text wins
  over a text changed on the phone since the last sync.
- `text` is not empty, has no tabs or line breaks, and is at most 120 bytes.
- Each message is at most 512 bytes and holds whole lines only, so the device may send several.
- The device treats an accepted write as saved and forgets its own copy. A phone that cannot take every
  line must refuse the write with an ATT error; the sync then fails and the device keeps everything.

### Changes message (device to phone)

```
CPTODO 1
<id>\t<state>
<id>\t<state>
```

`state` is `1` for done and `0` for not done. Each line sets that item's state; it is not a toggle.
Each message is at most 512 bytes and holds whole lines only, so the device may send several. The
phone ignores ids it no longer has. Only items whose state differs from the last snapshot are sent.

### Snapshot (phone to device)

```
CPTODO 1
<id>\t<state>\t<text>
<id>\t<state>\t<text>
END <n>
```

- Items are shown in the order given.
- `text` may be empty, but the tab before it is still required. It must not contain tabs or line
  breaks, and is cut to 120 bytes on the device at a character boundary.
- Blank lines are ignored and not counted.
- `n` is the number of item lines and must match, or the device refuses the snapshot. Nothing but
  blank lines may follow the `END` line.
- The device keeps the first 50 items and says the list was cut. Lines with a bad id or state, and
  repeated ids, are skipped (they still count toward `n`).
- Snapshots over 16 KB are refused.

The `END` line lets the device tell a complete snapshot from a cut-off one, so a snapshot that
ends exactly on a 512-byte boundary needs no extra empty read.

## Phone app checklist

- Advertise the service UUID while the sync screen is in the foreground. iOS moves service UUIDs
  of a background app into the overflow area, where the device cannot see them.
- Apply each edits and changes message as it arrives.
- On a cursor write of `0`, build and freeze the snapshot. On other offsets, serve from the frozen
  snapshot. Return an empty value for a cursor offset at or past its end.
- Ignore duplicate ids and unknown ids in changes messages.
- Serve **Edits**, or items added on the device never reach the phone.

## Security

There is no pairing or encryption. Any phone nearby that advertises the service UUID can be
picked, and anyone within radio range can read the list during a sync. Do not keep private
information in to-do items.
