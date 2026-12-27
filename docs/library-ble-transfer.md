# Library transfer over Bluetooth

The companion app sends publication files to the X4. The same document is in the firmware and
the app repositories.

## Roles

The phone is the GATT **peripheral** and advertises the service while its Library tab is on
screen. The X4 is the **central**: its radio only connects outward, so every transfer is
started on the X4 (Today > Library > Download from app, or the power button). No pairing.

| What | UUID | Properties |
| --- | --- | --- |
| Service | `0a9f5ae7-7cd0-43bd-8755-dfe8669b17bc` | |
| Request | `8d7ea61c-5bdf-4a38-a3f9-733e92c2c5dd` | write |
| Data | `c78aaeb6-d25e-41e3-921b-65a6af810450` | notify |
| Time | `4b0c5256-b866-4f6c-94cf-464fe6857c1e` | read, 8 bytes: UTC seconds, little-endian |

The X4 asks for an MTU of 251 and a 15 to 30 ms connection interval.

## Requests

Integers are little-endian. One request per write, written with response.

| Byte 0 | Rest | Meaning |
| --- | --- | --- |
| 1 | offset u32, length u32 | read the manifest |
| 2 | offset u32, length u32, file name | read a file |
| 3 | file name | the X4 has this file |

## Data

Each notification is the offset u32 of its bytes, then the bytes. The phone answers a read
with exactly `min(length, size - offset)` bytes, in order. A read at or past the end, or of a
file the phone does not offer, is answered with one notification that carries no bytes.
An answer shorter than `length` (the manifest) ends with such an empty notification too.

The X4 asks for at most 4096 bytes at a time and asks again from the same offset if a frame is
missing or late (8 s, three tries). A new request replaces the one being answered.

## Manifest

UTF-8 text of at most 1024 bytes and 12 files:

```
CPLIB 1
<size in bytes>\t<CRC-32 in hex>\t<file name>
END
```

File names are at most 39 characters of letters, digits, `_`, `-` and `.`, do not start with
`.`, end in `.jwpub`, and carry `E` or `S` after the first `_`, followed by `_` or `.`
(`es27_E.jwpub`, `mwb_S_202701.jwpub`). The X4 skips lines with other names and writes to
`/jwpub/E` or `/jwpub/S`.

## Receiving

The X4 reports files already on the card (matched by name only) with a type 3 request and reads the others into
`<name>.<crc>.part`. A broken transfer resumes from the part's length. A finished part is
checked against the CRC-32, renamed, and reported with type 3.
