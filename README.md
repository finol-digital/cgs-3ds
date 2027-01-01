# cgs-3ds

[Card Game Simulator](https://www.cardgamesimulator.com/) for the Nintendo 3DS family
(developed on a New Nintendo 2DS XL), as native homebrew.

- `app/` – 3DS client (C/C++, devkitPro: devkitARM, libctru, citro2d). A card table for
  one player or for multiplayer over Wi-Fi, a deck editor and a card viewer. It downloads games from
  [CGS Games](https://cgs.games) or any other address ([how to](docs/DEVELOPMENT.md#adding-games))
- `receiver/` – sends dev builds and games to the console over Wi-Fi
- `tools/converter/` – converts a CGS game on a PC into a [3DS game pack](docs/PACK_FORMAT.md) (C#). The
  website has [its own](https://github.com/finol-digital/cgs-games/tree/main/lib/pack) for downloads
- `tools/bridge/` – lets the 3DS join multiplayer games of CGS on other platforms, through a PC
  ([how to use it](docs/DEVELOPMENT.md#cross-play-with-cgs)) (C#)
- [`protocol/`](protocol/README.md) – CGS Table Protocol (CTP) for multiplayer, which this app and the bridge speak

See [docs/PLAN.md](docs/PLAN.md) for the plan and roadmap, and
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) to build and run the app.

Licensed under the [MIT License](LICENSE).
