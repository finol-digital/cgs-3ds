# cgs-3ds Plan

Status: draft, 2026-11-01. Owner: David Finol.

## Goal

Play Card Game Simulator (CGS) games on the Nintendo 3DS family, starting with
a New Nintendo 2DS XL dev/debug unit. Requirements:

1. The three built-in CGS games must work well: Standard Playing Cards, Mahjong,
   Dominoes (`Card-Game-Simulator/Assets/StreamingAssets/*@www.cardgamesimulator.com`).
2. Any CGS game (the `cgs.json` / `FinolDigital.Cgs.Json` ecosystem) should work,
   within hardware limits.
3. Cross-platform multiplayer with every CGS platform (desktop, mobile, web,
   XR) and 3DS-to-3DS.

## Constraints and decisions

| # | Decision | Reason |
|---|----------|--------|
| D1 | Native C/C++ homebrew with devkitPro (devkitARM, libctru, citro2d/citro3d) | No CTR-SDK access. Unity dropped 3DS after 2017.4, and CGS needs Unity 6. The 3DS has no .NET runtime and its browser has no WebAssembly. |
| D2 | Reuse CGS *data formats*, not code | `cgs.json`, `AllCards.json`/`AllSets.json`, decks, and image URL templates are the compatibility contract. |
| D3 | The converter for downloads lives in the CGS Games repo (`lib/pack`), in TypeScript. The PC-side one lives here (`tools/`), in C# | The website can convert any game on request, without a PC or a catalog of packs to host; its server runs only Node.js. The one in C# works offline, and can reference `FinolDigital.Cgs.Json` so it parses games exactly as CGS does. Both must write the same packs. Later it moves to the `FinolDigital.Cgs.Json` repo with the other shared logic (including from `Card-Game-Simulator-XR`). |
| D4 | Cross-play needs a new, open, engine-neutral protocol (working name **CGS Table Protocol, CTP**) | CGS multiplayer is Netcode for GameObjects (~300 RPC/NetworkVariable sites) over Unity Transport plus Unity Relay/Lobby. Rebuilding it in C, and authenticating with Unity Services from a 3DS, are both impractical. `tools/bridge` does both on a PC instead, for the 3DS players in its network. |
| D5 | Develop on an emulator (Azahar/Lime3DS/Citra-family) first, then on hardware | The debug unit is valuable and hard to replace. Hardware access must never block development. |
| D6 | MIT license (public repo) | Permissive and common for homebrew. MIT code can move into the MPL-2.0 shared repos later; MPL-2.0 CGS code must not be copied in here (dependencies such as `FinolDigital.Cgs.Json` via NuGet are fine). |

### Target hardware (New 2DS XL)

- CPU: ARM11 MPCore at 804 MHz (New-3DS clock and L2 cache via `osSetSpeedupEnable`).
- RAM: about 124 MB per app by default, up to about 178 MB with extended memory mode on New-3DS.
- GPU: PICA200. Textures must be power-of-two and at most 1024×1024. Use ETC1, RGB565 or RGBA4 to save memory.
- Screens: 400×240 top, 320×240 resistive touch bottom. No stereoscopic 3D on the 2DS.
- Network: 2.4 GHz 802.11b/g only, with WEP/WPA/WPA2 (no WPA3). The system TLS is outdated, so bundle mbedTLS.
- Local wireless (UDS) for 3DS-to-3DS play without an access point.

### Debug-unit specifics (verify in Phase 0)

**Resolved 2026-12-22:** the unit boots into CTR DevMenu, which installs and runs our dev-signed
`.cia` (`make cia`) on stock firmware. No CFW, ntrboot or NAND changes are needed. These builds are
limited to 64 MB of memory, so size the Phase 2 budgets for that. The notes below apply only
if a firmware-level change is ever needed.

The debug unit runs development-signed firmware. Before changing anything on it:

1. Find out its exact type (e.g. PARTNER-CTR Debugger vs. a CTR debug "panda" unit), firmware version, and region.
2. Find out how to run unsigned homebrew on a debug unit. Retail CFW guides
   (boot9strap/Luma3DS) assume retail keys. Debug units need dev-specific builds and
   steps, and retail-signed `.cia` files will not install. Prefer the route
   that changes the least, e.g. `.3dsx` through a Homebrew Launcher.
3. Back up NAND and OTP before any firmware-level change.
4. Until this is solved, all work continues on the emulator.

## Architecture

```
cgs-3ds/
  app/            3DS client (C/C++, devkitARM, citro2d) -> .3dsx (+ .cia later)
  tools/converter C# (.NET) CLI: CGS game -> 3DS game pack
  protocol/       CTP spec + test vectors (later moves to FinolDigital.Cgs.Json)
  docs/
```

### 3DS game pack (converter output)

Big games (thousands of cards and large JSON files) cannot be parsed or held in
memory on the 3DS, so the converter does the heavy work:

- Game metadata from `cgs.json` that the client needs (card size, play mat, zones, properties to
  show, and so on).
- A binary card index sorted by name, readable in pages instead of all at once.
- Two textures per card: a thumbnail (up to 64×128) and a zoom size (up to 256×512). Card backs,
  play mat and banner are converted the same way.
- The game's built-in decks, already resolved to cards.
- A version and content hash.

This is one `.cgspack` file per game, specified in [PACK_FORMAT.md](PACK_FORMAT.md).

Packs are downloaded on the device from CGS Games, which converts them on request, or copied to the SD
card. Nothing is stored on the server. See [PACK_FORMAT.md](PACK_FORMAT.md#downloads).

### 3DS client

- Rendering with citro2d. Top screen: zoomed card, table overview, scoreboard.
  Bottom screen: hand, selected zone, menus (touch plus D-pad/Circle Pad).
- Image cache: a fixed-size LRU of GPU textures, filled in the background on a
  worker thread from the pack on SD.
- Game logic modeled on CGS's table model: board/play mat, card zones,
  stacks, cards (face up/down, rotation, owner), counters, dice.
- Decks: import and export CGS deck text formats.
- Networking: CTP client and host (see below), over TCP/WebSocket on
  infrastructure Wi-Fi and over UDS for local play.

## Cross-platform multiplayer: CGS Table Protocol (CTP)

CTP is a small, documented, host-authoritative protocol for a shared table.
It is written down as a spec with test vectors so C (3DS), C# (Unity CGS, XR)
and JavaScript (web) implementations stay compatible.

Version 1 is specified in [protocol/README.md](../protocol/README.md), and the 3DS app plays with it over LAN. What follows is
the plan it came from; where they differ, the specification counts.

- **Model:** the host holds the authoritative table state (game id and version,
  players, stacks/zones, cards with id, position, rotation, face and owner,
  counters, dice). Clients send intents (move, flip, shuffle, draw, roll, and so on).
  The host validates them and broadcasts state changes. A full snapshot is sent on join and resync.
- **Encoding:** binary (e.g. CBOR or a custom fixed layout) with a version
  handshake. Card ids are CGS card ids, so every client resolves images on its own.
- **Transports:**
  - LAN: TCP plus UDP broadcast discovery (works on 3DS, desktop and mobile).
  - Internet: the relay that CGS has already (**Unity Relay and Lobby**), through
    `tools/bridge` on a PC near the 3DS. A relay of our own, for example WebSockets on
    Cloudflare, would only be needed for 3DS players without a PC.
  - 3DS local wireless: CTP frames over UDS (3DS-to-3DS only).
- **Playing with Unity CGS:**
  1. *Bridge (done):* `tools/bridge` speaks CTP with the 3DS players and joins a CGS
     host as a normal player for each of them, so CGS needs no change.
  2. *Native (later, needs work in the CGS repo):* CGS can join CTP rooms, including 3DS-hosted and
     relay-hosted ones. CTP may eventually replace NGO in CGS and XR, which also
     removes the Unity Relay/Lobby dependency.
- **Mixed tables:** each client must have the game installed (on 3DS, the pack).
  The handshake checks the game id and version.

## Phases

| Phase | Deliverable | Exit criteria |
|-------|-------------|---------------|
| 0. Foundations | devkitPro toolchain, `app/` skeleton (Makefile, CI build of `.3dsx`), emulator workflow; debug-unit homebrew research and NAND backup | Hello-world runs in the emulator and on the 2DS; documented, reversible debug-unit setup |
| 1. Converter | `tools/converter` for the 3 built-in games, with unit tests against CGS's own copies | Packs for Standard Playing Cards, Mahjong, Dominoes; images are exact or close matches |
| 2. Viewer | Load a pack, browse/search cards, zoomed view on top screen | 60 fps scrolling; memory stays within a fixed budget for all 3 games |
| 3. Solo table | Play mat, zones, stacks, drag/flip/rotate, shuffle/draw, counters, dice, built-in decks | One full solo game of each built-in game playable |
| 4. CTP spec | `protocol/` spec, test vectors, C reference library; LAN host/join between 3DS units (emulator plus hardware) | Two 3DS units play Standard Playing Cards over LAN and over UDS. *Done over LAN, tested in an emulator with a player on a PC; two consoles and UDS are open* |
| 5. Unity bridge | `tools/bridge`, in this repo instead of the one of CGS | A 3DS joins a desktop-hosted CGS LAN room and both sides see the same state. *Done, tested with an emulator and a desktop build of CGS* |
| 6. Internet relay | The bridge through CGS's existing Unity Relay and Lobby, instead of a relay of our own | 3DS ↔ desktop/mobile/web play over the Internet. *Done with a desktop host; open: rooms hosted by a 3DS, and playing without a PC* |
| 7. Ecosystem | Converter for all games, on-device download, deck import | Most catalog games playable; documented limits for very large games. *Downloads done, by catalog and by URL; 58 of the 61 different games listed in December 2026 convert* |
| 8. Consolidation | Move converter, CTP spec and shared logic to `FinolDigital.Cgs.Json`; CGS and XR adopt native CTP | One shared implementation per language |

## Open questions

- Whether CTP should replace NGO in CGS/XR or exist next to it permanently.
- Size limits for very large games (e.g. Magic). A pack can have 2 GB, or about 16,000 images, which takes hours to
  download. Possible answers: partial packs by set, or downloading images on demand.
