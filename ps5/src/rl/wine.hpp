// RecompLauncher for PS5 - Running a recomp's Windows build through prospero-win.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// RecompLauncher carries prospero-win's runner (Wine for PS5) inside its own
// title. Playing a game means writing the game's profile where the runner
// reads it and restarting the title into the runner with "profile=<id>"; when
// the game ends, the runner starts RecompLauncher again.
//
// On the console:
//   /data/recomplauncher/wine/
//   ├── profiles/<id>.profile         one per installed recomp (this file's format)
//   └── prefixes/recomps/             the Windows the recomps share (from the template)
//       └── drive_c/Games/<Folder>/   each recomp's files, seen as C:\Games\<Folder>
//
// A profile is prospero-win's strict INI: an unknown key or value refuses the
// whole file, so only keys its parser knows are written (src/pw_app_profile.c
// and src/pw_game_profile.h in prospero-win v0.3.0).

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace rl::wine
{

// The prefix every recomp shares. Recomps are portable: each keeps its saves
// beside itself or in its own AppData folder, so one Windows is enough.
constexpr const char *kPrefix = "recomps";

enum class Architecture
{
    unknown,
    pe32,
    pe64,
};

// What a Windows program is built for, from its PE header.
Architecture architecture_of(const std::string &path);

struct Layout
{
    std::string root = "/data/recomplauncher/wine";

    std::string profiles() const;
    std::string profile_path(std::string_view id) const;
    std::string prefix() const;
    // Where recomps are installed: the prefix's C:\Games.
    std::string games() const;
};

// C:\Games\<Folder>\<relative path with backslashes>.
std::string windows_path(std::string_view folder, std::string_view relative);

struct Profile
{
    std::string id;   // a-z, 0-9 and '-', at most 64
    std::string name; // shown in logs; at most 96 bytes
    std::string executable;        // a Windows path
    std::string working_directory; // a Windows path
    std::string arguments;         // one line
    Architecture architecture = Architecture::pe64;
    bool show_fps = false;
    // [runtime] thread_scheduling: the game's threads take turns on the CPUs.
    // Without it a thread that spins while it waits can keep a core to itself
    // and starve the console's own programs (Earthworm Jim HD froze the PS5).
    bool thread_scheduling = false;
    // [input] mouse = right_stick, touchpad = mouse_left: the pad also moves
    // the Windows pointer, for a game that asks for its files in a Windows
    // dialog (N64Recomp games pick their ROM that way). The game keeps its
    // XInput controller.
    bool pad_pointer = false;
    // Launch options' variables the runner passes on (only the names it
    // allows, see allowed_env_name); at most five.
    std::vector<std::pair<std::string, std::string>> env;
};

// A profile id from a catalog id: lower case, a-z 0-9 and '-' only.
std::string profile_id(std::string_view catalog_id);

// Whether the runner passes a variable of this name to the game: names that
// start with PW_, DXVK_, VKD3D_, MESA_, GALLIUM_, ZINK_, RADV_ or VK_.
bool allowed_env_name(std::string_view name);

// Sets variables every program in the prefix starts with: HKCU\Environment in
// its user.reg, which Wine reads into a new process's environment. This is
// how a game gets RECOMPLAUNCHER_DATA and other names the runner's profile
// can't carry. The names set last time and not in vars are taken out again
// (their list is kept in <prefix>/recomplauncher-env.txt).
bool set_prefix_environment(const std::string &prefix, const std::vector<std::pair<std::string, std::string>> &vars,
                            std::string *error);

// The profile's text, or empty with *error set when a value can't be written
// (too long, a line break, an architecture that isn't known).
std::string profile_text(const Profile &profile, std::string *error);

} // namespace rl::wine
