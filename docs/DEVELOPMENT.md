# Development

How to build the 3DS client (`app/`) and run it in an emulator or on hardware.

## Toolchain

The client is built with devkitPro: devkitARM, libctru and citro2d/citro3d.

**Option A: Docker (no install).** This is what CI uses.

```sh
docker run --rm -u $(id -u):$(id -g) -v "$PWD":/src -w /src/app devkitpro/devkitarm make
```

**Option B: native install.** Follow the
[devkitPro getting-started guide](https://devkitpro.org/wiki/Getting_Started) to install
`dkp-pacman`. Then:

```sh
sudo dkp-pacman -S 3ds-dev
export DEVKITPRO=/opt/devkitpro DEVKITARM=/opt/devkitpro/devkitARM   # add to your shell profile
make -C app
```

Either option produces `app/cgs-3ds.3dsx`. Every push and pull request also builds it in
GitHub Actions; download it from the run's **Artifacts**.

## Emulator (Azahar)

Development happens on the emulator first (PLAN.md, D5).

1. Download Azahar from its [releases page](https://github.com/azahar-emu/azahar/releases)
   (`azahar.AppImage` on Linux) and `chmod +x` it.
2. Run the app: `./azahar.AppImage app/cgs-3ds.3dsx`, or use **File > Load File**.
3. Controls in the hello world: **A** flips the card, click or drag on the bottom screen to move
   it (the mouse is the stylus), **START** exits. Azahar's default keyboard mapping is in
   **Emulation > Configure > Controls**.

Azahar has no system files by default. That is fine for `.3dsx` homebrew, which uses only
emulated (HLE) services.

**GPU problems on Linux:** if Azahar crashes on start (e.g. `nouveau: kernel rejected pushbuf`),
use Mesa's software renderer:

```sh
LIBGL_ALWAYS_SOFTWARE=1 ./azahar.AppImage app/cgs-3ds.3dsx
```

Or switch the renderer to Vulkan or Software in **Emulation > Configure > Graphics**.

## Hardware

Once the console runs the Homebrew Launcher (see PLAN.md, Phase 0):

- Copy `cgs-3ds.3dsx` to `sdmc:/3ds/` and start it from the Homebrew Launcher, or
- Open the Homebrew Launcher, press **Y** to wait for 3dslink, then run `make -C app run`
  (or `3dslink app/cgs-3ds.3dsx -a <console IP>`) on the PC. The PC and console must be on the
  same network.
