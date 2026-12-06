#!/usr/bin/env python3
# RecompLauncher for PS5 - Make the Windows prefix recomps run in, as the console needs it.
# SPDX-License-Identifier: GPL-3.0-or-later
"""Make wine-template/: a Wine prefix the console's runner reads as it is.

The console's Wine cannot create a prefix (wineboot does not run in a PS5
title), so it is made here with the PC's Wine of the same revision and patches
(prospero-win's tools/build_host_wine.sh), then turned into what the console
needs the way prospero-win's pw_prefix.py push does:

- links become .pw-symlinks tables (a title cannot make links), and links out
  of the prefix become empty folders;
- the registry names wowprospero.dll as WoW64's i386 CPU, and that DLL goes in
  system32 (the console has no 32-bit mode);
- Windows' user folders are C:\\users\\prospero's, the user the runner is.

usage: make-wine-template.py --wine <host wine> --runtime <win dir> --prospero <checkout> --out <dir>
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

LINK_TABLE = ".pw-symlinks"
USER_DIRS = ("AppData/Local/Temp", "AppData/LocalLow", "AppData/Roaming", "Desktop", "Documents",
             "Saved Games")


def make_prefix(wine: Path, prefix: Path) -> None:
    env = dict(os.environ, USER="prospero", LOGNAME="prospero", WINEPREFIX=str(prefix),
               WINEARCH="win64", WINEDEBUG="-all",
               # No desktop entries on the PC, and neither Gecko nor Mono:
               # recomps use neither, and both are large.
               WINEDLLOVERRIDES="winemenubuilder.exe=d;mshtml=;mscoree=")
    subprocess.run([str(wine), "wineboot", "--init"], env=env, check=True)
    subprocess.run([str(wine.parent / "wineserver"), "-w"], env=env, check=True)


def unlink_home_folders(prefix: Path) -> None:
    """wineboot links Desktop, Documents and the like to the PC user's own
    folders; on the console they are real folders inside the prefix."""
    root = prefix.resolve()
    users = prefix / "drive_c" / "users"
    for user in sorted(users.iterdir()) if users.is_dir() else ():
        if user.is_symlink() or not user.is_dir():
            continue
        for entry in sorted(user.iterdir()):
            if entry.is_symlink() and not entry.resolve().is_relative_to(root):
                entry.unlink()
                entry.mkdir()


def write_console_tree(prefix: Path, out: Path, pw_prefix) -> int:
    files, dirs, links = pw_prefix.local_tree(prefix)
    for directory in sorted(dirs):
        (out / directory).mkdir(parents=True, exist_ok=True)
    for key, source in sorted(files.items()):
        target = out / key
        target.parent.mkdir(parents=True, exist_ok=True)
        if key in pw_prefix.REGISTRY:
            target.write_bytes(pw_prefix.to_console(key, source.read_bytes()))
        else:
            shutil.copyfile(source, target)
    for directory, table in sorted(links.items()):
        text = "".join(f"{name}\t{target}\n" for name, target in sorted(table.items()))
        (out / directory / LINK_TABLE).write_text(text)
    return len(files)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--wine", required=True, type=Path)
    parser.add_argument("--runtime", required=True, type=Path, help="the app's win/ folder")
    parser.add_argument("--prospero", required=True, type=Path, help="the prospero-win checkout")
    parser.add_argument("--out", required=True, type=Path)
    args = parser.parse_args()

    sys.path.insert(0, str(args.prospero / "tools"))
    import pw_prefix  # noqa: E402  (prospero-win's own conversion rules)

    cpu = args.runtime / "wine/lib/wine/x86_64-windows/wowprospero.dll"
    if not cpu.is_file():
        raise SystemExit(f"{cpu} is missing: the runtime has no 32-bit CPU for the console")
    with tempfile.TemporaryDirectory(prefix="rl-prefix-") as work:
        prefix = Path(work) / "prefix"
        make_prefix(args.wine, prefix)
        unlink_home_folders(prefix)
        shutil.rmtree(args.out, ignore_errors=True)
        count = write_console_tree(prefix, args.out, pw_prefix)
    shutil.copyfile(cpu, args.out / pw_prefix.CPU_DLL)
    home = args.out / "drive_c/users/prospero"
    for folder in USER_DIRS:
        (home / folder).mkdir(parents=True, exist_ok=True)
    (args.out / "drive_c/Games").mkdir(parents=True, exist_ok=True)
    print(f"wine template: {count} files in {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
