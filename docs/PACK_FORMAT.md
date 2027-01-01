# Game pack format (`.cgspack`), version 1

A pack is one file holding everything the 3DS client needs for one game. CGS Games writes it for games that
are [downloaded](#downloads), and `tools/converter` for those in a folder on a PC. One file is quicker to send and copy than thousands of small ones, FAT32 slows down in large
folders, and card ids need not be valid file names.

All numbers are little-endian `u32` unless noted. `NONE` is `0xFFFFFFFF`. Everything the client
reads often is a fixed-size record, so it can seek to record *n* without parsing.

## Header (48 bytes)

| Offset | Type | Field |
|--------|------|-------|
| 0 | 4 bytes | `CGSP` |
| 4 | u16 | Version (1). Clients must refuse other versions |
| 6 | u16 | Section count |
| 8 | u32 | File size |
| 12 | u32 | 0 |
| 16 | 32 bytes | SHA-256 of everything after the header. Identifies the pack's content |

The section table follows, 16 bytes each: a 4-character tag, offset from the start of the file,
length in bytes, and record count. Sections start on 16-byte boundaries. Ignore unknown tags.

## Sections

| Tag | Record fields | Notes |
|-----|---------------|-------|
| `META` | – | UTF-8 JSON, below |
| `STRS` | – | NUL-terminated UTF-8 strings. A *string* field elsewhere is an offset into this section; 0 is empty |
| `SETS` | string code, string name | |
| `BACK` | string id, image | Extra card backs. The default back is in `META` |
| `CARD` | string id, string name, set, back, image, property row, source position | Sorted by name (ignoring case), then set, then id |
| `PROP` | one string per `cardProperties` entry | The text to show, with enums already resolved. Several values are joined with ` \| ` |
| `PRAW` | one string per `cardProperties` entry | The values as in the game's data, for filters. Several values are joined with ` \| `. Same records as `PROP`. Older packs lack this section |
| `DECK` | string name, first `DCRD` record, number of `DCRD` records | |
| `DCRD` | card, count | |
| `LANG` | string code, offset in `LIDX`, number of labels, offset in `LSTR`, length in `LSTR` | The languages of the game, such as `pt-BR`. Older packs lack this and the next two sections |
| `LIDX` | – | Strings of each language, below |
| `LSTR` | – | The text of each language, NUL-terminated |
| `IMGS` | thumbnail offset, thumbnail length, zoom offset, zoom length | Offsets are within `THMB` and `ZOOM` |
| `THMB`, `ZOOM` | – | `.t3x` textures. Both can be the same part of the file, with the images in any order |
| `ISRC` | – | The URL of each image, NUL-terminated, in the order of `IMGS`. Only in packs that were downloaded |

*set*, *back*, *image*, *property row* and *card* are record indexes. *back* is `NONE` for the
game's default back, and *image* is `NONE` if the game has no image. A game card that lists several
`backs` becomes one card per back: `<id>` for the default, `<id>.<back id>` for others. They share
an image and property row.

An image whose lengths are 0 is missing. Clients show the card without it.

### Languages

A client loads one language: its part of `LIDX` and `LSTR`. The part of `LIDX` has a string for each of:

1. The labels: the name of the game, then for each of `cardProperties` its `display`, its `displayEmpty`
   and the `display` of each of its `values`. Then `gamePlayDeckName`, the `name` of each of `gamePlayZones`
   and the `group` of each of `extras`; packs converted before 2027 lack these, which the number of labels tells
2. The name of each `CARD`, `SETS` and `DECK` record
3. The text of each property, as in `PROP`

Here a string is an offset into the language's part of `LSTR`, or `NONE` if it is the same as in the rest
of the pack. Where a translation is missing, these already are those of the game's default language.

## Images

Each image is a standard `.t3x` (load it with `Tex3DS_TextureImport`) with one sub-texture and LZ11
compression. Opaque images are RGB565, others RGBA8 with straight alpha.

Images keep their own aspect ratio, which can differ slightly from `cardSize`, and are never
enlarged. Thumbnails fit 64×128 and zooms 256×512 (or 128×64 and 512×256 for wide images), so one
takes at most 32 KB or 512 KB of texture memory.

## Metadata

`META` uses the names and meanings of
[cgs.json](https://github.com/finol-digital/FinolDigital.Cgs.Json) for the fields the client needs,
such as `name`, `cardSize`, `cardProperties` and `gamePlayZones`. It differs in these:

- `id`: the CGS game id, `<name>@<host>`
- `autoUpdateUrl`: where to download the game again to update it. Left out if unknown
- `languages`: for each `LANG` record, its `code` and the translated `name` of the game. `defaultLocale` is
  the one to use if the user's language is missing
- `cardProperties`: those inside objects are listed by their path, such as `stats.attack` or
  `faces[].text`, instead of the object. `display` is always set. Enums have `values`, a list of `key`, `display` and
  `flag`, the bit CGS uses for it in searches such as `suit=4`
- `extras`: left out if there are none
- `gameStartDecks`: names of `DECK` entries
- `gameBoardCards`: each of the `boards` has the index of its `image`. Boards without one are left out
- `images`: image indexes for `cardBack`, `banner` and `playMat`, each left out if missing

## Downloads

[CGS Games](https://github.com/finol-digital/cgs-games) converts a game on request (`lib/pack` in its repo), from
the URL of any public `cgs.json`. Its [API](https://cgs.games/developers) is made so that the server stores
nothing and the client can continue after an interruption:

1. `GET /api/3ds/pack?url=<autoUpdateUrl>` returns a pack without images: all records in `IMGS` are 0, and `THMB`
   and `ZOOM` are empty and both start at the end of the file.
2. `POST /api/3ds/images` takes up to 8 URLs from `ISRC`, one per line. The answer starts with two lengths for each:
   of its thumbnail and of its zoom texture, both 0 if it failed. The textures follow in the same order, each
   padded to 4 bytes. The client appends them to the file and fills in the `IMGS` records.
3. When it has all images, the client sets the lengths of `THMB` and `ZOOM`, both to the rest of the file, and
   the file size in the header. Until then the file cannot be opened as a pack.

The hash stays that of the pack without images, as the same files always give the same one. An unfinished
download with the same hash can be continued. Errors have a `message` in JSON to show to the player.
