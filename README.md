# cgs-3ds

[Card Game Simulator](https://www.cardgamesimulator.com/) for the Nintendo 3DS family
(developed on a New Nintendo 2DS XL), as native homebrew.

- `app/` – 3DS client (C/C++, devkitPro: devkitARM, libctru, citro2d). A solo card table, a
  deck editor and a card viewer for now
- `receiver/` – sends dev builds and games to the console over Wi-Fi
- `tools/converter/` – converts a CGS game into a [3DS game pack](docs/PACK_FORMAT.md) (C#)
- `protocol/` – CGS Table Protocol (CTP) for cross-platform multiplayer *(planned)*

See [docs/PLAN.md](docs/PLAN.md) for the plan and roadmap, and
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) to build and run the app.

Licensed under the [MIT License](LICENSE).
