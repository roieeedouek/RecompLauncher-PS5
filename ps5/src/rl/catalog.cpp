// RecompLauncher for PS5 - The recomps that can run on a PS5, from recomplauncher.com.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/catalog.hpp"

#include <algorithm>

namespace rl
{

namespace
{

bool ends_with_folded(std::string_view text, std::string_view tail)
{
    if (text.size() < tail.size())
        return false;
    return lower(text.substr(text.size() - tail.size())) == tail;
}

std::vector<std::string> strings(const json::Value &list)
{
    std::vector<std::string> out;
    for (const json::Value &item : list.items())
    {
        if (item.is_string())
            out.emplace_back(item.str());
    }
    return out;
}

Game game_from(const json::Value &app)
{
    Game game;
    game.id = app["id"].str();
    game.name = app["name"].str();
    game.game = app["game"].str();
    game.origin = app["origin"].str();
    game.repo = app["repo"].str();
    game.version = app["version"].str();
    game.tag = app["tag"].str();
    game.size = app["size"].str();
    game.blurb = app["blurb"].str();
    game.description = app["description"].str();
    game.needs = app["needs"].str();
    game.author = app["author"].str();
    game.license = app["license"].str();
    game.genre = app["genre"].str();
    game.icon = app["icon"].str();
    game.cover = app["cover"].str();
    game.hero = app["hero"].str();
    game.logo = app["logo"].str();
    game.asset_pattern = app["assets"]["windows"].str();
    const json::Value &boot = app["boot"];
    game.start = boot["start"].str();
    const json::Value &files = boot["files"];
    game.files_how = files["how"].str();
    game.files_folder = files["folder"].str();
    game.files_flag = files["flag"].str();
    game.files_env = files["env"].str();
    game.boot_args = boot["args"].str();
    game.boot_setup = boot["setup"].str();
    game.files_accepts = files["accepts"].str();
    game.files_what = files["what"].str();
    game.tags = strings(app["tags"]);
    game.features = strings(app["features"]);
    game.downloads = static_cast<std::int64_t>(app["downloads"].num());
    game.stars = static_cast<std::int64_t>(app["stars"].num());
    game.order = static_cast<int>(app["order"].num());
    return game;
}

// The other words a file name uses for a processor the PS5's Wine can't run.
bool names_arm(std::string_view name)
{
    const std::string folded = lower(name);
    return folded.find("arm64") != std::string::npos ||
           folded.find("aarch64") != std::string::npos;
}

bool names_windows(std::string_view name)
{
    const std::string folded = lower(name);
    for (const char *word : {"windows", "win64", "win32", "win-", "-win", "_win", "msvc"})
    {
        if (folded.find(word) != std::string::npos)
            return true;
    }
    return false;
}

} // namespace

std::string lower(std::string_view text)
{
    std::string out(text);
    for (char &c : out)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    }
    return out;
}

bool contains_folded(std::string_view text, std::string_view needle)
{
    if (needle.empty())
        return true;
    return lower(text).find(lower(needle)) != std::string::npos;
}

bool wild(std::string_view pattern, std::string_view name)
{
    const std::string p = lower(pattern);
    const std::string n = lower(name);
    std::size_t pi = 0;
    std::size_t ni = 0;
    std::size_t star = std::string::npos;
    std::size_t mark = 0;
    while (ni < n.size())
    {
        const bool same = pi < p.size() && (p[pi] == '?' || p[pi] == n[ni]);
        if (same)
        {
            ++pi;
            ++ni;
            continue;
        }
        if (pi < p.size() && p[pi] == '*')
        {
            star = pi;
            mark = ni;
            ++pi;
            continue;
        }
        if (star == std::string::npos)
            return false;
        pi = star + 1;
        ++mark;
        ni = mark;
    }
    while (pi < p.size() && p[pi] == '*')
        ++pi;
    return pi == p.size();
}

bool looks_like_windows_zip(std::string_view name)
{
    return ends_with_folded(name, ".zip") && names_windows(name) && !names_arm(name);
}

bool playable_on_ps5(const json::Value &app)
{
    if (app["soon"].boolean() || app["archived"].boolean())
        return false;
    const std::string_view pattern = app["assets"]["windows"].str();
    if (!ends_with_folded(pattern, ".zip"))
        return false;
    // The pattern ending in .zip is the build; a list entry that says the
    // build is an installer or isn't a game is believed over the file name.
    const std::string_view kind = app["boot"]["kind"].str();
    return kind != "installer" && kind != "not-a-game" && kind != "source";
}

const Game *Catalog::find(std::string_view id) const
{
    for (const Game &game : games)
    {
        if (game.id == id)
            return &game;
    }
    return nullptr;
}

std::string Catalog::origin_name(std::string_view id) const
{
    for (const Origin &origin : origins)
    {
        if (origin.id == id)
            return origin.name;
    }
    return std::string(id);
}

bool parse_catalog(std::string_view text, Catalog *out, std::string *error)
{
    *out = Catalog();
    json::Cursor cursor(text);
    std::string key;
    if (!cursor.begin_object())
    {
        *error = cursor.error();
        return false;
    }
    while (cursor.next_key(&key))
    {
        if (key == "updated")
        {
            json::Value updated;
            if (!cursor.read(&updated))
                break;
            out->updated = updated.str();
            continue;
        }
        if (key == "origins")
        {
            json::Value origins;
            if (!cursor.read(&origins))
                break;
            for (const json::Value &origin : origins.items())
                out->origins.push_back({std::string(origin["id"].str()), std::string(origin["name"].str())});
            continue;
        }
        if (key != "apps")
        {
            if (!cursor.skip())
                break;
            continue;
        }
        if (!cursor.begin_array())
            break;
        // One app at a time: its tree is dropped before the next is read.
        while (cursor.next_item())
        {
            json::Value app;
            if (!cursor.read(&app))
                break;
            ++out->listed;
            if (playable_on_ps5(app))
                out->games.push_back(game_from(app));
        }
    }
    if (!cursor.ok())
    {
        *error = cursor.error();
        return false;
    }
    std::stable_sort(out->games.begin(), out->games.end(),
                     [](const Game &a, const Game &b) { return a.downloads > b.downloads; });
    return true;
}

bool pick_release_file(std::string_view releases_json, const Game &game, ReleaseFile *out,
                       std::string *error)
{
    json::Value releases;
    if (!json::parse(releases_json, &releases, error))
        return false;
    if (!releases.is_array())
    {
        // gh.php passes GitHub's error object on ("API rate limit exceeded").
        const std::string_view message = releases["message"].str("not a release list");
        *error = std::string(message);
        return false;
    }
    const json::Value *chosen = nullptr;
    for (const json::Value &release : releases.items())
    {
        if (!game.tag.empty() && release["tag_name"].str() == game.tag)
        {
            chosen = &release;
            break;
        }
    }
    for (const json::Value &release : releases.items())
    {
        if (chosen != nullptr)
            break;
        if (release["draft"].boolean() || release["prerelease"].boolean())
            continue;
        chosen = &release;
    }
    if (chosen == nullptr)
    {
        *error = "The project has no release yet.";
        return false;
    }
    const json::Value *file = nullptr;
    for (const json::Value &asset : (*chosen)["assets"].items())
    {
        const std::string_view name = asset["name"].str();
        if (!game.asset_pattern.empty() && wild(game.asset_pattern, name) && !names_arm(name))
        {
            file = &asset;
            break;
        }
    }
    for (const json::Value &asset : (*chosen)["assets"].items())
    {
        if (file != nullptr)
            break;
        if (looks_like_windows_zip(asset["name"].str()))
            file = &asset;
    }
    if (file == nullptr)
    {
        *error = "Release " + std::string((*chosen)["tag_name"].str()) + " has no Windows .zip.";
        return false;
    }
    out->tag = (*chosen)["tag_name"].str();
    out->name = (*file)["name"].str();
    out->url = (*file)["browser_download_url"].str();
    out->size = static_cast<std::int64_t>((*file)["size"].num());
    const std::string_view digest = (*file)["digest"].str();
    out->sha256 = digest.substr(0, 7) == "sha256:" ? lower(digest.substr(7)) : std::string();
    if (out->url.empty())
    {
        *error = "The release file has no download address.";
        return false;
    }
    return true;
}

} // namespace rl
