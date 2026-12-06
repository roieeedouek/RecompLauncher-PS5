// RecompLauncher for PS5 - Installing a recomp, and what the player set up for it.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/install.hpp"

#include "rl/files.hpp"
#include "rl/http.hpp"
#include "rl/json.hpp"
#include "rl/manifest.hpp"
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

constexpr const char *kMarker = ".recomplauncher.json";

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
    std::string out = "{\n  \"format\": 1,\n";
    out += "  \"id\": " + json::quote(installed.id) + ",\n";
    out += "  \"name\": " + json::quote(installed.name) + ",\n";
    out += "  \"version\": " + json::quote(installed.version) + ",\n";
    out += "  \"tag\": " + json::quote(installed.tag) + ",\n";
    out += "  \"file\": " + json::quote(installed.file) + ",\n";
    out += "  \"program\": " + json::quote(installed.program) + ",\n";
    out += "  \"game_files\": " + files + ",\n";
    out += "  \"game_path\": " + json::quote(installed.game_path) + ",\n";
    out += "  \"launch_options\": " + json::quote(installed.launch_options) + ",\n";
    out += std::string("  \"prepared\": ") + (installed.prepared ? "true" : "false") + ",\n";
    out += "  \"program_choice\": " + json::quote(installed.program_choice) + ",\n";
    out += std::string("  \"share_cpu\": ") + (installed.share_cpu ? "true" : "false") + ",\n";
    out += std::string("  \"pad_pointer\": ") + (installed.pad_pointer ? "true" : "false") + ",\n";
    out += "  \"installed\": " + std::to_string(static_cast<long long>(installed.installed_at)) + ",\n";
    std::string picks = "{";
    for (const auto &pick : installed.picks)
    {
        if (picks.size() > 1)
            picks += ", ";
        picks += json::quote(pick.first) + ": " + std::to_string(pick.second);
    }
    out += "  \"picks\": " + picks + "},\n";
    std::string inputs = "{";
    for (const auto &input : installed.input_paths)
    {
        if (inputs.size() > 1)
            inputs += ", ";
        inputs += json::quote(input.first) + ": " + json::quote(input.second);
    }
    out += "  \"input_paths\": " + inputs + "}\n}\n";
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
    out->game_path = value["game_path"].str();
    out->launch_options = value["launch_options"].str();
    out->prepared = value["prepared"].boolean();
    out->program_choice = value["program_choice"].str();
    out->share_cpu = value["share_cpu"].boolean();
    out->pad_pointer = value["pad_pointer"].boolean();
    out->installed_at = static_cast<std::int64_t>(value["installed"].num());
    for (const auto &pick : value["picks"].members())
        out->picks[pick.first] = static_cast<int>(pick.second.num());
    for (const auto &input : value["input_paths"].members())
        out->input_paths[input.first] = input.second.str();
    out->folder = folder;
    return true;
}

// Where a game is unpacked first: a folder on the same drive as the games
// root, so the finished folder lands with one rename, but outside it.
std::string staging_for(const Places &places, const Game &game)
{
    files::make_dirs(places.data_root);
    if (files::same_volume(places.data_root, places.games_root))
        return files::join(places.data_root, "staging/" + game.id);
    return files::join(files::parent(places.games_root), ".recomplauncher-staging/" + game.id);
}

// Copies into the new install every file of the old one that the new release
// doesn't have: what the recomp wrote beside itself (saves, settings) and
// what the player added. A file the release ships is the release's.
void keep_written_files(const std::string &old_folder, const std::string &new_folder)
{
    for (const std::string &relative : files::walk(old_folder))
    {
        if (relative == kMarker)
            continue;
        const std::string to = files::join(new_folder, relative);
        if (files::exists(to))
            continue;
        std::string ignored;
        files::make_dirs(files::parent(to));
        files::copy_file(files::join(old_folder, relative), to, {}, &ignored);
    }
}

bool same_file_name(const std::string &a, const std::string &b)
{
    return lower(a) == lower(b);
}

} // namespace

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
    for (const files::Entry &entry : files::list(places.games_root))
    {
        if (!entry.dir || entry.name.empty() || entry.name[0] == '.')
            continue;
        Installed installed;
        if (read_marker(files::join(places.games_root, entry.name), &installed))
            out.push_back(installed);
    }
    return out;
}

const Installed *find_installed(const std::vector<Installed> &list, const std::string &id)
{
    for (const Installed &installed : list)
    {
        if (installed.id == id)
            return &installed;
    }
    return nullptr;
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

bool install(const Game &game, const Places &places, const Report &report, const std::atomic<bool> &cancel,
             Installed *out, std::string *error)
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

    const std::string &import_root = places.games_root;
    files::make_dirs(import_root);
    const std::string staging = staging_for(places, game);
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

    step(Progress::Stage::finish, 0, 0);
    const std::string target = files::join(import_root, folder_name(game));
    Installed installed;
    installed.id = game.id;
    installed.name = game.name;
    installed.version = game.version;
    installed.tag = file.tag;
    installed.file = file.name;
    installed.program = choose_program(programs, game);
    installed.installed_at = static_cast<std::int64_t>(std::time(nullptr));
    // An update keeps what the player set up, and what the recomp wrote
    // beside itself that the release doesn't replace (its saves).
    Installed before;
    const bool updating = read_marker(target, &before);
    if (updating)
    {
        installed.game_path = before.game_path;
        installed.launch_options = before.launch_options;
        installed.prepared = before.prepared;
        installed.program_choice = before.program_choice;
        installed.share_cpu = before.share_cpu;
        installed.pad_pointer = before.pad_pointer;
        installed.picks = before.picks;
        installed.input_paths = before.input_paths;
        keep_written_files(target, game_folder);
        installed.game_files = before.game_files;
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

bool set_game_file(const Installed &installed, const Game &game, const std::string &source, const Report &report,
                   const std::atomic<bool> &cancel, std::string *error)
{
    Installed updated = installed;
    Manifest manifest;
    const bool by_path = read_manifest(installed.folder, &manifest) && !manifest.inputs.empty();
    if (by_path || game.files_how == "flag" || game.files_how == "env")
    {
        // The recomp reads the copy where it is: only its path is kept.
        updated.game_path = source;
        if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
        {
            *error = "The choice couldn't be saved.";
            return false;
        }
        return true;
    }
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
    const bool copied = files::is_dir(source) ? files::copy_tree(source, destination, copying, error)
                                             : files::copy_file(source, destination, copying, error);
    if (!copied)
        return false;
    if (std::find(updated.game_files.begin(), updated.game_files.end(), relative) == updated.game_files.end())
        updated.game_files.push_back(relative);
    if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
    {
        *error = "The file is in place, but its record couldn't be saved.";
        return false;
    }
    return true;
}

bool set_program_choice(const Installed &installed, const std::string &program, std::string *error)
{
    if (!program.empty() && !files::is_file(files::join(installed.folder, program)))
    {
        *error = program + " isn't in the game's folder.";
        return false;
    }
    Installed updated = installed;
    updated.program_choice = program;
    if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
    {
        *error = "The choice couldn't be saved.";
        return false;
    }
    return true;
}

bool set_share_cpu(const Installed &installed, bool on, std::string *error)
{
    Installed updated = installed;
    updated.share_cpu = on;
    if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
    {
        *error = "The choice couldn't be saved.";
        return false;
    }
    return true;
}

bool set_pad_pointer(const Installed &installed, bool on, std::string *error)
{
    Installed updated = installed;
    updated.pad_pointer = on;
    if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
    {
        *error = "The choice couldn't be saved.";
        return false;
    }
    return true;
}

bool mark_prepared(const Installed &installed, std::string *error)
{
    Installed updated = installed;
    updated.prepared = true;
    if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
    {
        *error = "Can't record that the setup step ran.";
        return false;
    }
    return true;
}

bool set_launch_options(const Installed &installed, const std::string &text, std::string *error)
{
    Installed updated = installed;
    updated.launch_options = text;
    if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
    {
        *error = "The launch options couldn't be saved.";
        return false;
    }
    return true;
}

bool set_setting_pick(const Installed &installed, const std::string &setting_id, int choice, std::string *error)
{
    Installed updated = installed;
    updated.picks[setting_id] = choice;
    if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
    {
        *error = "The choice couldn't be saved.";
        return false;
    }
    return true;
}

bool set_input_path(const Installed &installed, const std::string &input_id, const std::string &source,
                    std::string *error)
{
    Installed updated = installed;
    if (input_id == "game")
        updated.game_path = source;
    else
        updated.input_paths[input_id] = source;
    if (!files::write_atomic(files::join(installed.folder, kMarker), marker_json(updated)))
    {
        *error = "The choice couldn't be saved.";
        return false;
    }
    return true;
}

std::string input_path(const Installed &installed, const std::string &input_id)
{
    if (input_id == "game")
        return installed.game_path;
    const auto found = installed.input_paths.find(input_id);
    return found != installed.input_paths.end() ? found->second : std::string();
}

bool remove(const Installed &installed, std::string *error)
{
    if (!files::remove_tree(installed.folder))
    {
        *error = "Some files in " + installed.folder + " couldn't be deleted.";
        return false;
    }
    return true;
}

bool needs_game_file(const Installed &installed, const Game &game)
{
    // The release's own file names what it needs: here its copy, "game".
    Manifest manifest;
    if (read_manifest(installed.folder, &manifest) && !manifest.inputs.empty())
    {
        for (const ManifestInput &input : manifest.inputs)
        {
            if (!input.optional && input_path(installed, input.id).empty())
                return true;
        }
        return false;
    }
    if (game.files_how == "flag" || game.files_how == "env")
        return installed.game_path.empty();
    if (game.files_how == "folder")
        return installed.game_files.empty();
    return false;
}

} // namespace rl
