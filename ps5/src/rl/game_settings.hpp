// RecompLauncher for PS5 - The settings a release lists in recomplauncher.json.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A setting either writes keys in the game's settings file ("in" a config
// id) or adds arguments when the game starts ("in": "args"). The rules are
// the desktop launcher's (src-tauri/src/profile.rs: current, pick,
// setting_args), so a release behaves the same on both.

#pragma once

#include "rl/manifest.hpp"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace rl
{

// The choice each command-line setting is on: setting id -> choice index.
using SettingPicks = std::map<std::string, int>;

struct SettingState
{
    int choice = 0;        // the choice shown
    bool applies = true;   // false greys it out (its "when" doesn't match)
    bool editable = true;  // false when its file is one the PS5 can't edit
};

// The file behind a config id, as a console path; empty when the release has
// no such config or none of its places applies.
std::string settings_file_path(const Manifest &manifest, std::string_view config_id, const PathContext &console);

// One state per manifest.settings entry, in the same order.
std::vector<SettingState> current_settings(const Manifest &manifest, const PathContext &console,
                                           const SettingPicks &picks);

// Writes a file setting's choice into its file. A command-line setting has
// nothing to write: its pick is stored with the game (see Installed).
bool write_setting_choice(const Manifest &manifest, const PathContext &console, const ManifestSetting &setting,
                          int choice, std::string *error);

// The arguments the command-line settings add on Play, before placeholders
// are filled in.
std::vector<std::string> setting_arguments(const Manifest &manifest, const SettingPicks &picks);

} // namespace rl
