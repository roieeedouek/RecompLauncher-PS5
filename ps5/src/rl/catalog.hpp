// RecompLauncher for PS5 - The recomps that can run on a PS5, from recomplauncher.com.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The PS5 plays a recomp's Windows build through Playden's runtime kit
// (prospero-win), so the list is the website's PC catalog cut down to what
// can be handed to Playden as a game folder: a Windows build that is a .zip
// with the program inside. Installers (.exe, .msi), other archives and
// entries that are not games are left out for now.

#pragma once

#include "rl/json.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rl
{

struct Game
{
    std::string id;
    std::string name;
    std::string game;   // the original game's name
    std::string origin; // its console id: n64, x360, ps2...
    std::string repo;   // owner/name on GitHub (or a GitLab path)
    std::string version;
    std::string tag; // the release the catalog describes
    std::string size;
    std::string blurb;
    std::string description;
    std::string needs;
    std::string author;
    std::string license;
    std::string genre;
    std::string icon;
    std::string cover;
    std::string hero;
    std::string logo;
    // The release file for Windows, with * and ? wildcards.
    std::string asset_pattern;
    // The program that starts the game (boot.start), when the list knows it.
    std::string start;
    // How the player's own game files get to the recomp (boot.files): "self"
    // (the game asks for them), "folder" (they go in a folder of the install),
    // others or empty when not known.
    std::string files_how;
    std::string files_folder;  // how = folder: where the copy goes in the install
    std::string files_flag;    // how = flag: the argument that takes its path
    std::string files_env;     // how = env: the variable that holds its path
    std::string files_accepts; // "file", "folder", "folder or iso"...
    std::string files_what;
    // Arguments the recomp always gets (boot.args), one line.
    std::string boot_args;
    // The recomp's own setup program (boot.setup), run once before playing:
    // it builds the game from the player's copy (or compiles its shaders).
    std::string boot_setup;
    std::vector<std::string> tags;
    std::vector<std::string> features;
    std::int64_t downloads = 0;
    std::int64_t stars = 0;
    int order = 0;
};

struct Origin
{
    std::string id;
    std::string name;
};

struct Catalog
{
    std::vector<Game> games;
    std::vector<Origin> origins;
    std::string updated;
    // Entries in the website's list, before the PS5 cut.
    std::size_t listed = 0;

    const Game *find(std::string_view id) const;
    std::string origin_name(std::string_view id) const;
};

// Reads pc-catalog.json. Games come out most downloaded first.
bool parse_catalog(std::string_view text, Catalog *out, std::string *error);

// Whether an app from the list can be handed to Playden (see the file comment).
bool playable_on_ps5(const json::Value &app);

// `*` any run of characters, `?` one; letter case doesn't matter. The same
// rule as the desktop launcher (assets.rs wild).
bool wild(std::string_view pattern, std::string_view name);

struct ReleaseFile
{
    std::string tag;
    std::string name;
    std::string url;
    std::string sha256; // lower-case hex, empty when GitHub gave none
    std::int64_t size = 0;
};

// Picks the Windows build from a release list (gh.php's answer): the release
// the catalog names when it is there, else the newest that is not a draft or
// a pre-release; in it, the file the pattern matches, else the likeliest
// Windows x64 .zip.
bool pick_release_file(std::string_view releases_json, const Game &game, ReleaseFile *out,
                       std::string *error);

// Whether a release file name looks like a Windows x64 zip (the fallback when
// the catalog's pattern matches nothing).
bool looks_like_windows_zip(std::string_view name);

// Case-insensitive search and sort helpers.
std::string lower(std::string_view text);
bool contains_folded(std::string_view text, std::string_view needle);

} // namespace rl
