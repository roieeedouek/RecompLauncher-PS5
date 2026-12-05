// RecompLauncher for PS5 - Installing a recomp as a game folder for Playden.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// RecompLauncher doesn't run games on the PS5. Playden does: it takes Windows
// game folders from its import folders and gives each one its own PS5 title
// running on prospero-win (Wine for PS5). So installing a recomp here means
// leaving a finished game folder where Playden looks:
//
//   <import root>/<Game name>/
//   ├── <the recomp's release, unpacked>
//   └── playden/
//       ├── icon.png             its tile on PS5 Home (Playden reads it)
//       ├── background.png       behind the tile (Playden reads it)
//       └── recomplauncher.json  what was installed (Playden ignores it)
//
// Import roots are /data/playden-import on the console and playden/import on
// an exFAT USB drive or M.2 SSD (docs/importing-games.md in playden-ps5).
// When the player moves a game into Playden's storage, the folder, ours
// included, goes to /data/playden-games/local-<id>; scan() finds it there too.

#pragma once

#include "rl/catalog.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace rl
{

// Where things go. The defaults are the console's; tests and the PC tool
// point them at a scratch folder.
struct Places
{
    std::string data_root = "/data/recomplauncher"; // cache, staging, log
    std::string site = "https://recomplauncher.com";
    // Folders Playden imports from, in the order they are offered.
    std::vector<std::string> import_roots;
    // Where Playden keeps games it copied or moved into its storage.
    std::vector<std::string> playden_game_roots;
    // The console's folders: drives are looked for again on each rescan.
    bool on_console = false;

    // The console's: the drop folder, then any drive with playden/import.
    static Places console();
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
    // Files the player added with Easy Setup (relative to folder).
    std::vector<std::string> game_files;
    // In Playden's own storage: Playden owns it now, and removes it.
    bool in_playden = false;
};

// Every game folder with our marker under the import roots and Playden's
// game roots.
std::vector<Installed> scan(const Places &places);
const Installed *find_installed(const std::vector<Installed> &list, const std::string &id);

// A plain ASCII folder name for a game: Playden plays a folder in place only
// when its path is ASCII, and Windows refuses some characters.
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
        art,
        finish,
    };
    Stage stage = Stage::release;
    std::int64_t done = 0;
    std::int64_t total = 0;
};
using Report = std::function<void(const Progress &)>;

// Installs (or updates) game into import_root. cancel stops it between and
// during steps; nothing half-done is left in the import folder either way.
bool install(const Game &game, const Places &places, const std::string &import_root,
             const Report &report, const std::atomic<bool> &cancel, Installed *out,
             std::string *error);

// Easy Setup for a recomp that reads the player's game from a folder of its
// install (boot.files.how = "folder"): copies source there and records it.
bool add_game_file(const Installed &installed, const Game &game, const std::string &source,
                   const Report &report, const std::atomic<bool> &cancel, std::string *error);

// Deletes a game folder in an import root. A game in Playden's storage is
// Playden's to remove, so that is refused.
bool remove(const Installed &installed, std::string *error);

// What the player needs to do in Playden next, in one sentence.
std::string next_step_in_playden(const Installed &installed);

} // namespace rl
