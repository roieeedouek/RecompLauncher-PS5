# RecompLauncher for PS5

RecompLauncher's catalog on a jailbroken PS5: browse the recomps on recomplauncher.com with a
controller, install one, set it up with your own copy, and play it, all in one app.

The PS5 can't run a recomp's Windows build by itself, so the app carries a Windows runner:
[prospero-win](https://github.com/mpereiraesaa/prospero-win) (Wine for PS5), built for this app's
title. Play writes the game's profile and restarts the app into the runner; when the game ends, the
runner starts RecompLauncher again.

```
recomplauncher.com ──catalog──▶ RecompLauncher (PPSA97700) ──release .zip──▶ GitHub
                                      │ install, your game file, launch options
                                      ▼
   /data/recomplauncher/wine/prefixes/recomps/drive_c/Games/<Game>/   (C:\Games\<Game> in Windows)
                                      │ Play: profiles/<id>.profile, then the title restarts
                                      ▼
                     wine-runner.bin (prospero-win) runs the game ──▶ back to RecompLauncher
```

Recomps that are ported to run natively on PS5 are in [RecompStore](https://github.com/elripalda/RecompStore);
this app is for the PC recomps.

## What it does

- **Catalog:** every recomp on recomplauncher.com whose Windows build is a portable `.zip`
  (2017 of 2397 on 2026-12-05), most downloaded first, with covers. L1/R1 switch between
  All recomps, Installed and Search; Triangle searches by name, game or console.
- **Install, update, reinstall, remove,** from the release the catalog names on GitHub
  (through recomplauncher.com/api/gh.php). Every download is checked against GitHub's SHA-256.
  An update keeps what the game wrote beside itself (saves, settings) and what you added.
- **Your game file,** the way the catalog's `boot.files` says the recomp reads it: copied into a
  folder of the install (`folder`), or its path passed as an argument (`flag`). Pick a file, or
  press Square to use a whole folder (an extracted disc). From a USB drive or `/data`. A release
  whose `recomplauncher.json` names its inputs (a Switch game, its update, `prod.keys`, firmware,
  DLC) gets one row for each; the recomp reads each file where it is. An optional one left out
  drops its argument, as on the desktop.
- **Launch options,** typed on the on-screen keyboard, read the way Steam reads them:
  `--fullscreen`, or `DXVK_HUD=fps %command% --fullscreen`.
- **Settings,** the game's own options its release lists in `recomplauncher.json` (`settings`):
  left and right change one. A choice is written into the game's TOML or INI settings file
  (`config`), or, for `"in": "args"`, added to the command line on Play. Sliders, key bindings
  and JSON settings files aren't shown yet.
- **Run its setup:** a recomp whose release has its own setup program (`boot.setup`, an `.exe`
  that builds the game from your copy or compiles its shaders) runs it in the runner first.
- **Play:** the first time, the app copies its Windows (a template prefix) into place; then each
  game runs in it with the DualSense as its XInput controller. Hold Options and Create for 3 s to
  close a game.

## What you need on the console

kstuff, ShadowMountPlus (puts the app on Home), elfldr on port 9021 (runs the helper that gives the
app `/data` access) and an FTP server such as zftpd to install the app. Tested on firmware 13.60.
Nothing else: no Playden and no separate prospero-win.

## Build

Linux or WSL with Clang 18, lld 18, Python 3, curl, ninja and pkg-config (the PC preview also
needs Mesa's EGL and libcurl's development files).

```sh
cd ps5
tools/build-wine-runner.sh build/wine-runner      # prospero-win's runner for PPSA97700, and its runtime
# the PC's Wine of the same revision (prospero-win's tools/build_host_wine.sh), then:
tools/make-wine-template.py --wine <host wine> --runtime build/wine-runner/win \
    --prospero .deps/prospero-win/source-v0.3.0 --out build/wine-runner/wine-template
USE_CCACHE=0 make app          # dist/PPSA97700: fetches the pinned SDKs on first run
USE_CCACHE=0 make test-unit    # unit tests for the core (sanitizers on)
tools/host-snapshots.sh        # the real app on the PC, scripted buttons, PNGs in build/snapshots
tools/deploy-curl.sh <PS5 IP>  # copy dist/PPSA97700 to /data/homebrew over FTP (port 2120)
```

ShadowMountPlus finds the new folder within a few seconds and adds **RecompLauncher** to Home.
`host/rl_cli.cpp` runs the install pipeline from a terminal (`catalog`, `install`, `scan`).

### Developer requests

For testing without a controller, write one line to `/data/homebrew/PPSA97700/dev/request.txt`
over FTP: `open <id> <token>`, `install <id> <token>` or `shot <name> <token>`. The app reads it
twice a second, acts once per token and deletes it. `shot` saves the screen (960x540 BMP) to
`/data/recomplauncher/dev/`. The app's log is `/data/recomplauncher/log.txt`.

## How it is built

The interface is [ps5-homebrew-ui](https://github.com/leolobato/ps5-homebrew-ui) (OpenGL on
ps5-opengl), vendored here at `635d165` without its demo designs, on the
[ps5-native-app-boilerplate](https://github.com/leolobato/ps5-native-app-boilerplate) build.
`src/rl/` is RecompLauncher's own code:

| File | What it does |
| --- | --- |
| `catalog.*` | Reads pc-catalog.json in place, one app at a time (the app has a 128 MiB heap); picks a release's Windows file with the desktop's wildcard rule |
| `install.*` | Staging on the same drive, unpacking, program choice, the marker file, one rename into C:\\Games; your game file and launch options |
| `play.*`, `wine.*` | Launch options, the runner's profile (checked against prospero-win's parser), the template prefix's first copy |
| `game_settings.*`, `settings_file.*` | A release's settings: the choice shown, writing it into the game's file line by line (the desktop's rules), the command-line picks |
| `zip.*`, `sha256.*` | Unpacking (stored, deflate, Zip64, CRC-checked, no paths outside the target) and checking downloads |
| `http.*` | libcurl with OpenSSL from PacBrew: the console's own HTTPS stops working once the app has `/data` |
| `service.*` | Worker threads with 1 MiB stacks for the network and the disk; the frame never waits |
| `app.*` | The screens |

Things learnt on the console (firmware 13.60):

- The app gets `/data` from Lapy's exact-title helper sent to elfldr. Upstream Lapy `54a095c` faulted
  (SIGILL); Playden's fork `66ab4f1` with payload SDK v0.42 works, so `tools/build-lapy-helper.py`
  pins that.
- `statvfs` and `statfs` link but aren't there at run time: the call jumps to address 0. Free space
  comes from libkernel's `_fstatfs`, looked up with `sceKernelDlsym`, as Playden does.
- The app's programs need the execute bit, or the console refuses the title (`0x80aa001a`,
  errno 13). `tools/deploy-curl.sh` sets it.
- zftpd answers 550 when asked to delete a file that isn't there, which stops `tools/deploy.sh`.
- The runner looks for its runtime under `/app0` and `/mnt/sandbox/<title>_000/app0`. Elevated it
  can't see `/app0`, and the console numbers the sandbox per launch, so `tools/build-wine-runner.sh`
  adds the app's real folder, `/data/homebrew/<title>`, to that list and to the way back.

## Not done yet

- Recomps whose Windows build is an installer, `.7z` or `.rar` (about 270), are left out of the list.
- Setup reads the catalog's `boot.files`: `folder` and `flag` work; `env` works only for variables
  the runner passes (`PW_`, `DXVK_`, `VKD3D_`, `MESA_`, `GALLIUM_`, `ZINK_`, `RADV_`, `VK_`);
  `extract` (unpacking a disc image first) and the release's own `recomplauncher.json` (inputs,
  `prepare`, `start.args`) aren't read yet.
- A setup step that is a `.bat` or `.cmd` can't run: the console's Wine doesn't start other programs.
- Whether a recomp runs is up to prospero-win (v0.3.0). Tested on firmware 13.60 (2026-12-06):
  Zelda 64: Recompiled v1.2.2, installed and started by this app, runs in the runner (a Vulkan
  swapchain on screen, audio, minutes without a fault) before a ROM is picked. Others are untested.
- English only; saves, cloud saves, player reports and Big Picture extras are not ported.
- The catalog parser, asset picking and program choice are written again in C++ here; they follow
  the Rust core (`src-tauri/src/catalog.rs`, `assets.rs`, `install.rs`) but are not shared with it.

Licensed GPL-3.0-or-later, like RecompLauncher and the kit. Third-party notices: `THIRD_PARTY_NOTICES.md`.
