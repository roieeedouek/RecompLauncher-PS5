// RecompLauncher for PS5 - Installing a recomp, and what the player set up for it.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A recomp's Windows build is unpacked into the Windows prefix the app's
// runner plays it in (see rl/wine.hpp), as C:\Games\<Game name>:
//
//   /data/recomplauncher/wine/prefixes/recomps/drive_c/Games/<Game name>/
//   ├── <the recomp's release, unpacked>
//   └── .recomplauncher.json   what was installed and what the player set up
//
// The folder is the game's whole install: saves the recomp keeps beside
// itself live there too, so an update keeps everything the release doesn't
// replace.

#pragma once

#include "rl/game_settings.hpp"

#include "rl/catalog.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace rl
{

// Where things go. The defaults are the console's; tests and the PC tool
// point them at a scratch folder.
struct Places
{
    std::string data_root = "/data/recomplauncher"; // cache, staging, log
    std::string site = "https://recomplauncher.com";
    // Where games are installed: the shared prefix's C:\Games.
    std::string games_root = "/data/recomplauncher/wine/prefixes/recomps/drive_c/Games";

    std::string catalog_url() const;
    std::string releases_url(const std::string &repo) const;
    std::string cache_folder() const;
    std::string art_folder() const;
};

// The installed copy of one recomp, read from its marker file.
struct Installed
{
    std::string id;
    std::string name;
    std::string version;
    std::string tag;
    std::string file;
    std::string program; // relative to folder, '/' between parts
    std::string folder;  // the game folder
    // Files the player copied in with Easy Setup (relative to folder).
    std::vector<std::string> game_files;
    // The player's own copy, where the recomp reads it from its place
    // (boot.files how = flag or env): a console path.
    std::string game_path;
    // The player's launch options, as typed.
    std::string launch_options;
    // The release's prepare step ran (for one that names no done files).
    bool prepared = false;
    // The program the player picked for Play (Game Executable on the
    // desktop), relative to the folder; empty plays the way the release says.
    std::string program_choice;
    // The runner's thread scheduling for this game (Share the CPU).
    bool share_cpu = false;
    // The pad also drives the Windows pointer (Pad as mouse).
    bool pad_pointer = false;
    // When this version was installed (Unix seconds). Saving a setting keeps it.
    std::int64_t installed_at = 0;
    // The release's settings on the command line: setting id -> choice
    // (game_settings.hpp). Settings in a file live in that file.
    SettingPicks picks;
    // The release's other named inputs (an update, keys, firmware, DLC):
    // input id -> the console path the player picked. "game" is game_path.
    std::map<std::string, std::string> input_paths;
};

// Every game folder with our marker in the games root.
std::vector<Installed> scan(const Places &places);
const Installed *find_installed(const std::vector<Installed> &list, const std::string &id);

// A plain ASCII folder name for a game: the runner takes paths of at most
// 259 bytes, and Windows refuses some characters.
std::string folder_name(const Game &game);

// The program that starts the game among the folder's .exe files: the
// catalog's boot.start when it's there, else the one that isn't an
// installer, uninstaller, crash reporter or runtime setup.
std::string choose_program(const std::vector<std::string> &programs, const Game &game);
// The .exe files under folder (relative paths).
std::vector<std::string> programs_in(const std::string &folder);

struct Progress
{
    enum class Stage : std::uint8_t
    {
        release,
        download,
        verify,
        unpack,
        finish,
    };
    Stage stage = Stage::release;
    std::int64_t done = 0;
    std::int64_t total = 0;
};
using Report = std::function<void(const Progress &)>;

// Installs (or updates) game into the games root. cancel stops it between
// and during steps; nothing half-done is left in the games root either way.
bool install(const Game &game, const Places &places, const Report &report, const std::atomic<bool> &cancel,
             Installed *out, std::string *error);

// Easy Setup, the way the catalog's boot.files says the recomp reads the
// player's copy: how = folder copies source into that folder of the install;
// how = flag or env records its path for Play to pass on.
bool set_game_file(const Installed &installed, const Game &game, const std::string &source, const Report &report,
                   const std::atomic<bool> &cancel, std::string *error);

// Saves the program the player picked for Play; empty goes back to the
// release's own way.
bool set_program_choice(const Installed &installed, const std::string &program, std::string *error);

// Saves the game's Share the CPU choice.
bool set_share_cpu(const Installed &installed, bool on, std::string *error);

// Saves the game's Pad as mouse choice.
bool set_pad_pointer(const Installed &installed, bool on, std::string *error);

// Records that the release's prepare step ran.
bool mark_prepared(const Installed &installed, std::string *error);

// Saves the player's launch options for the game (checked at Play).
bool set_launch_options(const Installed &installed, const std::string &text, std::string *error);
// Remembers a command-line setting's choice.
bool set_setting_pick(const Installed &installed, const std::string &setting_id, int choice, std::string *error);
// Remembers the file or folder the player picked for one of the release's
// named inputs; the recomp reads it where it is.
bool set_input_path(const Installed &installed, const std::string &input_id, const std::string &source,
                    std::string *error);
// The path picked for a named input, or "" when none was.
std::string input_path(const Installed &installed, const std::string &input_id);

// Deletes a game's folder, saves beside it included.
bool remove(const Installed &installed, std::string *error);

// Whether the game still needs the player's copy (or another input the
// release requires) before Play is useful.
bool needs_game_file(const Installed &installed, const Game &game);

} // namespace rl
