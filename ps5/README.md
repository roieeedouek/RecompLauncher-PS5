# RecompLauncher for PS5

RecompLauncher's catalog on a jailbroken PS5: browse the recomps on recomplauncher.com with a
controller, install one, and play it from its own tile on the PS5 Home screen.

The PS5 can't run a recomp's Windows build by itself. [Playden](https://github.com/leolobato/playden-ps5)
can: it runs Windows programs through prospero-win (Wine for PS5) and gives each game its own PS5
title. So RecompLauncher for PS5 does what the desktop launcher does up to the point of playing
(find the release, download it, check it, unpack it, set it up) and hands the finished game folder
to Playden through Playden's documented import folder.

```
recomplauncher.com ──catalog──▶ RecompLauncher (PPSA97700) ──release .zip──▶ GitHub
                                      │
                                      ▼
            /data/playden-import/<Game>/          (or playden/import/ on an exFAT drive)
            ├── the recomp's Windows build
            └── playden/icon.png, background.png, recomplauncher.json
                                      │
                Playden › Import games › Look for games
                                      ▼
                  the game's own tile on PS5 Home (prospero-win)
```

Recomps that are ported to run natively on PS5 are in [RecompStore](https://github.com/elripalda/RecompStore);
this app is for the PC recomps.

## What it does

- **Catalog:** every recomp on recomplauncher.com whose Windows build is a portable `.zip`
  (2017 of 2397 on 2026-12-05), most downloaded first, with covers. L1/R1 switch between
  All recomps, Installed and Search; Triangle searches by name, game or console.
- **Install, update, reinstall, remove,** from the release the catalog names on GitHub
  (through recomplauncher.com/api/gh.php). Every download is checked against GitHub's SHA-256.
  Updates keep the game files you added.
- **Where:** console storage (`/data/playden-import`) or any exFAT USB drive or M.2 SSD with a
  `playden/import` folder.
- **Title art:** the catalog's icon and hero become Playden's `icon.png` (512x512) and
  `background.png`, so the game's PS5 tile has its own art.
- **Easy Setup (files in a folder):** for a recomp that reads your game from a folder of its
  install (`boot.files.how = "folder"`, Ship of Harkinian for example), *Add your game file* copies
  a file you pick from a USB drive or `/data` into place.
- **Follows Playden:** a game Playden moved into its storage (`/data/playden-games/local-*`) shows
  as *In Playden*; Playden owns it from then on.

## What you need on the console

The same payloads Playden needs (see its README): kstuff, ShadowMountPlus (puts the tile on Home),
elfldr on port 9021 (runs the helper that gives the app `/data` access), and Playden itself with
its runtime kit. An FTP server such as zftpd to install the app. Tested on firmware 13.60.

## Build

Linux or WSL with Clang 18, lld 18, Python 3, curl, ninja and pkg-config (the PC preview also
needs Mesa's EGL and libcurl's development files).

```sh
cd ps5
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
| `install.*` | The handoff to Playden: staging on the same drive, unpacking, program choice, title art, marker file, one rename into the import folder |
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

## Not done yet

- Recomps whose Windows build is an installer, `.7z` or `.rar` (about 270), are left out of the list.
- Easy Setup covers only "a file into a folder of the install". Disc images that need converting,
  keys and the other inputs `recomplauncher.json` can ask for are not read: the PS5 app uses the
  catalog's `boot.files` and never reads the release's own `recomplauncher.json` yet.
- No Playden recipe is written. Playden starts the folder's only program on its own and asks when
  there are several; the game page names the right one.
- Whether each recomp runs under prospero-win is up to Playden's runtime kit. Tested so far:
  Zelda 64: Recompiled v1.2.2, installed by this app and added with Playden › Import games ›
  Play from the drop folder, starts and shows its menu on firmware 13.60 (2026-12-06, before a ROM
  was picked). PGR2 Recomp is on Playden's compatibility list; others are untested.
- English only; saves, cloud saves, player reports and Big Picture extras are not ported.
- The catalog parser, asset picking and program choice are written again in C++ here; they follow
  the Rust core (`src-tauri/src/catalog.rs`, `assets.rs`, `install.rs`) but are not shared with it.

Licensed GPL-3.0-or-later, like RecompLauncher and the kit. Third-party notices: `THIRD_PARTY_NOTICES.md`.
