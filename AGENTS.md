# AGENTS.md

Guidelines for agents working on cgs-3ds.

- Read [docs/PLAN.md](docs/PLAN.md) first. It records the decisions (D1–D6) and phases.
- Related repos: `Card-Game-Simulator` (Unity app; reference for formats and table
  behavior), `FinolDigital.Cgs.Json` (shared formats; the converter and protocol will move there),
  `Card-Game-Simulator-XR`.
- Do not copy Unity/C# app code into the 3DS client. Reproduce behavior from the CGS data
  formats and observed behavior.
- No Nintendo SDK (CTR-SDK) material, keys, or proprietary firmware may enter this repo.
  `make cia` uses a developer-installed `makerom`, which contains such keys: never commit it or its
  `.cia` output, and never use it in CI.
- Test on an emulator first. Never script firmware-level changes on the debug unit; those are
  manual, documented, and reversible (NAND/OTP backed up first).
- This repo is MIT-licensed (see [LICENSE](LICENSE)). Source files start with the SPDX header
  `// SPDX-License-Identifier: MIT` (use the comment syntax of the language). Do not copy
  MPL-2.0 code from CGS into this repo; MPL code may only be used as an unmodified dependency.
- While the major version is 0, work directly on `main`: commit each finished code change and push it
  to GitHub right away, without a branch or pull request. Build and run the tests first.
- Never set a version by hand. Every commit is a new patch version and `vMAJOR.MINOR` tags start a
  new minor version (see [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md#versions)). Only tag when asked.
