// RecompLauncher for PS5 - Installing a recomp as a game folder for Playden.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/install.hpp"

#include "rl/art.hpp"
#include "rl/files.hpp"
#include "rl/http.hpp"
#include "rl/json.hpp"
#include "rl/sha256.hpp"
#include "rl/zip.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <unistd.h>

namespace rl
{

namespace
{

constexpr const char *kMarker = "playden/recomplauncher.json";
// Playden's own sizes: a 512x512 icon is used as is; a background is scaled
// to 3840x2160, so 1920x1080 keeps the file small and still fills it.
constexpr int kIconSide = 512;
constexpr int kBackgroundWidth = 1920;
constexpr int kBackgroundHeight = 1080;

// Words in an .exe name that mean it isn't the game.
constexpr const char *kNotTheGame[] = {
    "unins",   "uninstall", "setup",   "install", "vc_redist", "vcredist", "dxsetup",
    "crash",   "dotnet",    "updater", "update",  "redist",    "ninja",    "cmake",
};

bool cancelled(const std::atomic<bool> &cancel, std::string *error)
{
    if (!cancel.load())
        return false;
    *error = "Stopped.";
    return true;
}

std::string base_lower(const std::string &path)
{
    return lower(files::base_name(path));
}

bool not_the_game(const std::string &path)
{
    const std::string name = base_lower(path);
    for (const char *word : kNotTheGame)
    {
        if (name.find(word) != std::string::npos)
            return true;
    }
    return false;
}

std::string marker_json(const Installed &installed)
{
    std::string files = "[";
    for (std::size_t i = 0; i < installed.game_files.size(); ++i)
    {
        if (i > 0)
            files += ", ";
        files += json::quote(installed.game_files[i]);
    }
    files += "]";
    const std::string installed_at = std::to_string(static_cast<long long>(std::time(nullptr)));
    std::string out = "{\n  \"format\": 1,\n";
    out += "  \"id\": " + json::quote(installed.id) + ",\n";
    out += "  \"name\": " + json::quote(installed.name) + ",\n";
    out += "  \"version\": " + json::quote(installed.version) + ",\n";
    out += "  \"tag\": " + json::quote(installed.tag) + ",\n";
    out += "  \"file\": " + json::quote(installed.file) + ",\n";
    out += "  \"program\": " + json::quote(installed.program) + ",\n";
    out += "  \"game_files\": " + files + ",\n";
    out += "  \"installed\": " + installed_at + "\n}\n";
    return out;
}

bool read_marker(const std::string &folder, Installed *out)
{
    std::string text;
    if (!files::read_file(files::join(folder, kMarker), &text, 64 * 1024))
        return false;
    json::Value value;
    if (!json::parse(text, &value) || !value.is_object())
        return false;
    out->id = value["id"].str();
    if (out->id.empty())
        return false;
    out->name = value["name"].str();
    out->version = value["version"].str();
    out->tag = value["tag"].str();
    out->file = value["file"].str();
    out->program = value["program"].str();
    for (const json::Value &file : value["game_files"].items())
        out->game_files.emplace_back(file.str());
    out->folder = folder;
    return true;
}

// Fetches a picture from the catalog (through the art cache) and decodes it.
bool fetch_picture(const Places &places, const std::string &url, art::Image *out, std::string *error)
{
    if (url.empty())
    {
        *error = "no picture";
        return false;
    }
    const std::string cached = art::cache_path(places.art_folder(), url);
    std::string bytes;
    if (!files::read_file(cached, &bytes, 32 << 20))
    {
        if (!http::get(url, &bytes, error, {}, 32 << 20))
            return false;
        files::make_dirs(places.art_folder());
        files::write_atomic(cached, bytes);
    }
    return art::decode(bytes, out, error);
}

// Title art for Playden. A picture that can't be had is skipped: Playden
// gives the title its own art then, which is not worth failing over.
void write_title_art(const Game &game, const Places &places, const std::string &folder)
{
    std::string error;
    art::Image icon;
    const std::string icon_url = game.icon.empty() ? game.cover : game.icon;
    if (fetch_picture(places, icon_url, &icon, &error))
        art::write_png(files::join(folder, "playden/icon.png"), art::fill(icon, kIconSide, kIconSide), true);
    art::Image hero;
    if (fetch_picture(places, game.hero, &hero, &error))
    {
        const art::Image background = art::fill(hero, kBackgroundWidth, kBackgroundHeight);
        art::write_png(files::join(folder, "playden/background.png"), background, false);
    }
}

// Where a game being installed into import_root is unpacked first: a folder
// on the same drive, so the finished folder lands with one rename, but
// outside the import folder, so Playden never lists half a game.
std::string staging_for(const Places &places, const std::string &import_root, const Game &game)
{
    files::make_dirs(places.data_root);
    if (files::same_volume(places.data_root, import_root))
        return files::join(places.data_root, "staging/" + game.id);
    return files::join(files::parent(import_root), ".recomplauncher-staging/" + game.id);
}

bool same_file_name(const std::string &a, const std::string &b)
{
    return lower(a) == lower(b);
}

} // namespace

Places Places::console()
{
    Places places;
    places.on_console = true;
    places.import_roots.push_back("/data/playden-import");
    // USB drives and the M.2 SSD (exFAT): playden/import at the drive's root.
    for (const char *drive : {"/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3", "/mnt/usb4",
                              "/mnt/usb5", "/mnt/usb6", "/mnt/usb7", "/mnt/ext0", "/mnt/ext1"})
    {
        const std::string root = files::join(drive, "playden/import");
        if (files::is_dir(root))
            places.import_roots.push_back(root);
    }
    places.playden_game_roots.push_back("/data/playden-games");
    return places;
}

std::string Places::catalog_url() const
{
    return site + "/pc-catalog.json";
}

std::string Places::releases_url(const std::string &repo) const
{
    return site + "/api/gh.php?repo=" + repo;
}

std::string Places::cache_folder() const
{
    return files::join(data_root, "cache");
}

std::string Places::art_folder() const
{
    return files::join(data_root, "cache/art");
}

std::vector<Installed> scan(const Places &places)
{
    std::vector<Installed> out;
    const auto look = [&](const std::string &root, bool in_playden)
    {
        for (const files::Entry &entry : files::list(root))
        {
            if (!entry.dir || entry.name.empty() || entry.name[0] == '.')
                continue;
            Installed installed;
            if (!read_marker(files::join(root, entry.name), &installed))
                continue;
            installed.in_playden = in_playden;
            out.push_back(installed);
        }
    };
    for (const std::string &root : places.import_roots)
        look(root, false);
    for (const std::string &root : places.playden_game_roots)
        look(root, true);
    return out;
}

const Installed *find_installed(const std::vector<Installed> &list, const std::string &id)
{
    // A copy Playden owns is the one the player plays: it wins over one still
    // waiting in an import folder.
    const Installed *found = nullptr;
    for (const Installed &installed : list)
    {
        if (installed.id != id)
            continue;
        if (found == nullptr || (installed.in_playden && !found->in_playden))
            found = &installed;
    }
    return found;
}

std::string folder_name(const Game &game)
{
    std::string out;
    bool space = false;
    for (const char c : game.name)
    {
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        const bool kept = letter || c == '-' || c == '_' || c == '(' || c == ')' || c == '\'' ||
                          c == '&' || c == '+' || c == ',' || c == '!' || c == '.';
        if (!kept)
        {
            space = !out.empty();
            continue;
        }
        if (space)
            out.push_back(' ');
        space = false;
        out.push_back(c);
    }
    // Windows reads a name ending in a dot or a space as another name.
    while (!out.empty() && (out.back() == '.' || out.back() == ' '))
        out.pop_back();
    if (out.empty() || out[0] == '.')
        return game.id;
    return out;
}

std::vector<std::string> programs_in(const std::string &folder)
{
    std::vector<std::string> out;
    for (const std::string &path : files::walk(folder))
    {
        const std::string name = lower(path);
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0)
            out.push_back(path);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string choose_program(const std::vector<std::string> &programs, const Game &game)
{
    if (!game.start.empty())
    {
        const std::string wanted = files::base_name(game.start);
        for (const std::string &program : programs)
        {
            if (same_file_name(files::base_name(program), wanted))
                return program;
        }
    }
    // The shallowest one that isn't a tool: a game's own program sits at the
    // top more often than its helpers do.
    std::string best;
    std::size_t best_depth = 0;
    for (const std::string &program : programs)
    {
        if (not_the_game(program))
            continue;
        const std::size_t depth = static_cast<std::size_t>(std::count(program.begin(), program.end(), '/'));
        if (best.empty() || depth < best_depth)
        {
            best = program;
            best_depth = depth;
        }
    }
    if (!best.empty())
        return best;
    return programs.empty() ? std::string() : programs.front();
}

bool install(const Game &game, const Places &places, const std::string &import_root,
             const Report &report, const std::atomic<bool> &cancel, Installed *out,
             std::string *error)
{
    Progress progress;
    const auto step = [&](Progress::Stage stage, std::int64_t done, std::int64_t total)
    {
        progress.stage = stage;
        progress.done = done;
        progress.total = total;
        if (report)
            report(progress);
    };

    step(Progress::Stage::release, 0, 0);
    std::string releases;
    if (!http::get(places.releases_url(game.repo), &releases, error))
    {
        *error = "Couldn't read the releases: " + *error;
        return false;
    }
    ReleaseFile file;
    if (!pick_release_file(releases, game, &file, error))
        return false;
    if (cancelled(cancel, error))
        return false;

    files::make_dirs(import_root);
    const std::string staging = staging_for(places, import_root, game);
    files::remove_tree(staging);
    if (!files::make_dirs(staging))
    {
        *error = "Can't write to " + files::parent(staging) + ".";
        return false;
    }
    const std::int64_t room = files::free_space(staging);
    // The download and what it unpacks to, with a margin for the unpacking.
    if (room >= 0 && file.size > 0 && room < file.size * 4)
    {
        *error = "Not enough free space on that storage for " + file.name + ".";
        files::remove_tree(staging);
        return false;
    }

    const std::string archive = files::join(staging, "download.zip");
    const auto downloading = [&](std::int64_t done, std::int64_t total)
    {
        step(Progress::Stage::download, done, total > 0 ? total : file.size);
        return !cancel.load();
    };
    if (!http::download(file.url, archive, error, downloading))
    {
        if (*error != "Stopped.")
            *error = "The download failed: " + *error;
        files::remove_tree(staging);
        return false;
    }

    if (!file.sha256.empty())
    {
        step(Progress::Stage::verify, 0, 0);
        const std::string actual = sha256_file(archive);
        if (actual != file.sha256)
        {
            *error = "The download doesn't match GitHub's checksum. Try again.";
            files::remove_tree(staging);
            return false;
        }
    }
    if (cancelled(cancel, error))
    {
        files::remove_tree(staging);
        return false;
    }

    std::vector<zip::Entry> entries;
    if (!zip::read_entries(archive, &entries, error))
    {
        files::remove_tree(staging);
        return false;
    }
    const std::string game_folder = files::join(staging, "game");
    const auto unpacking = [&](std::uint64_t done, std::uint64_t total)
    {
        step(Progress::Stage::unpack, static_cast<std::int64_t>(done), static_cast<std::int64_t>(total));
        return !cancel.load();
    };
    if (!zip::extract(archive, game_folder, zip::single_top_folder(entries), unpacking, error))
    {
        files::remove_tree(staging);
        return false;
    }
    ::unlink(archive.c_str());

    const std::vector<std::string> programs = programs_in(game_folder);
    if (programs.empty())
    {
        *error = "The release has no Windows program (.exe) in it.";
        files::remove_tree(staging);
        return false;
    }

    step(Progress::Stage::art, 0, 0);
    files::make_dirs(files::join(game_folder, "playden"));
    write_title_art(game, places, game_folder);

    step(Progress::Stage::finish, 0, 0);
    const std::string target = files::join(import_root, folder_name(game));
    Installed installed;
    installed.id = game.id;
    installed.name = game.name;
    installed.version = game.version;
    installed.tag = file.tag;
    installed.file = file.name;
    installed.program = choose_program(programs, game);
    // An update keeps what the player added with Easy Setup.
    Installed before;
    if (read_marker(target, &before))
    {
        for (const std::string &kept : before.game_files)
        {
            std::string ignored;
            const std::string to = files::join(game_folder, kept);
            files::make_dirs(files::parent(to));
            if (files::copy_file(files::join(target, kept), to, {}, &ignored))
                installed.game_files.push_back(kept);
        }
    }
    if (!files::write_atomic(files::join(game_folder, kMarker), marker_json(installed)))
    {
        *error = "Can't write the game's details.";
        files::remove_tree(staging);
        return false;
    }
    // The old copy goes aside before the new one goes in, so a failure in
    // between leaves the old one to put back.
    const std::string aside = staging + ".old";
    files::remove_tree(aside);
    const bool had_old = files::exists(target);
    if (had_old && ::rename(target.c_str(), aside.c_str()) != 0)
    {
        *error = "Can't replace the copy in " + target + ".";
        files::remove_tree(staging);
        return false;
    }
    if (!files::make_dirs(import_root) || ::rename(game_folder.c_str(), target.c_str()) != 0)
    {
        if (had_old)
            ::rename(aside.c_str(), target.c_str());
        *error = "Can't move the game into " + import_root + ".";
        files::remove_tree(staging);
        return false;
    }
    files::remove_tree(aside);
    files::remove_tree(staging);
    installed.folder = target;
    *out = installed;
    return true;
}

bool add_game_file(const Installed &installed, const Game &game, const std::string &source,
                   const Report &report, const std::atomic<bool> &cancel, std::string *error)
{
    const std::string folder_part = game.files_folder.empty() || game.files_folder == "." ? std::string() : game.files_folder;
    const std::string name = files::base_name(source);
    const std::string relative = folder_part.empty() ? name : folder_part + "/" + name;
    if (!zip::safe_name(relative))
    {
        *error = "The game's setup names a folder outside the game.";
        return false;
    }
    const std::string destination = files::join(installed.folder, relative);
    if (!files::make_dirs(files::parent(destination)))
    {
        *error = "Can't make " + files::parent(destination) + ".";
        return false;
    }
    const auto copying = [&](std::int64_t done, std::int64_t total)
    {
        if (report)
            report({Progress::Stage::finish, done, total});
        return !cancel.load();
    };
    if (!files::copy_file(source, destination, copying, error))
        return false;
    Installed updated = installed;
    if (std::find(updated.game_files.begin(), updated.game_files.end(), relative) == updated.game_files.end())
        updated.game_files.push_back(relative);
    if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
    {
        *error = "The file is in place, but its record couldn't be saved.";
        return false;
    }
    return true;
}

bool remove(const Installed &installed, std::string *error)
{
    if (installed.in_playden)
    {
        *error = "Playden has this game now. Remove it in Playden.";
        return false;
    }
    if (!files::remove_tree(installed.folder))
    {
        *error = "Some files in " + installed.folder + " couldn't be deleted.";
        return false;
    }
    return true;
}

std::string next_step_in_playden(const Installed &installed)
{
    if (installed.in_playden)
        return "In Playden. Play it from its tile on the PS5 Home screen.";
    return "Ready for Playden. Open Playden, choose Import games, then Look for games and pick \"" +
           files::base_name(installed.folder) + "\".";
}

} // namespace rl
