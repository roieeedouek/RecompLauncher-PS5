// RecompLauncher for PS5 - Getting a recomp ready to start in the runner.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/play.hpp"

#include "rl/files.hpp"

#include <cstdio>

namespace rl
{

namespace
{

constexpr std::string_view kCommand = "%command%";

bool variable_name_ok(std::string_view name)
{
    if (name.empty() || (name[0] >= '0' && name[0] <= '9'))
        return false;
    for (const char c : name)
    {
        const bool good = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!good)
            return false;
    }
    return true;
}

} // namespace

bool split_words(std::string_view text, std::vector<std::string> *out)
{
    out->clear();
    std::string word;
    bool in_word = false;
    bool quoted = false;
    for (const char c : text)
    {
        if (c == '"')
        {
            quoted = !quoted;
            in_word = true;
            continue;
        }
        const bool space = c == ' ' || c == '\t';
        if (space && !quoted)
        {
            if (in_word)
                out->push_back(word);
            word.clear();
            in_word = false;
            continue;
        }
        word.push_back(c);
        in_word = true;
    }
    if (quoted)
        return false;
    if (in_word)
        out->push_back(word);
    return true;
}

bool parse_launch_options(std::string_view text, LaunchOptions *out, std::string *error)
{
    *out = LaunchOptions();
    std::vector<std::string> words;
    if (!split_words(text, &words))
    {
        *error = "A quote in your launch options is never closed.";
        return false;
    }
    std::size_t command = words.size();
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (words[i] != kCommand)
            continue;
        if (command != words.size())
        {
            *error = "Put %command% in your launch options only once.";
            return false;
        }
        command = i;
    }
    if (command == words.size())
    {
        out->args = words;
        return true;
    }
    for (std::size_t i = 0; i < command; ++i)
    {
        const std::size_t equals = words[i].find('=');
        if (equals == std::string::npos)
        {
            *error = "Before %command%, launch options can only set variables, like NAME=value.";
            return false;
        }
        const std::string name = words[i].substr(0, equals);
        if (!variable_name_ok(name))
        {
            *error = "A variable's name can only have letters, digits and _, and can't start with a digit.";
            return false;
        }
        if (name.compare(0, 14, "RECOMPLAUNCHER") == 0)
        {
            *error = "Names starting with RECOMPLAUNCHER are the launcher's own, so launch options can't set them.";
            return false;
        }
        out->env.emplace_back(name, words[i].substr(equals + 1));
    }
    out->args.assign(words.begin() + static_cast<std::ptrdiff_t>(command) + 1, words.end());
    return true;
}

std::string quote_argument(std::string_view word)
{
    const bool plain = !word.empty() && word.find_first_of(" \t") == std::string_view::npos;
    if (plain)
        return std::string(word);
    return "\"" + std::string(word) + "\"";
}

std::string windows_path_of(std::string_view console_path)
{
    std::string out = "Z:";
    for (const char c : console_path)
        out += c == '/' ? '\\' : c;
    return out;
}

bool make_profile(const Installed &installed, const Game &game, wine::Profile *out, std::string *error)
{
    const std::string folder = files::base_name(installed.folder);
    const std::string program = files::join(installed.folder, installed.program);
    wine::Profile profile;
    profile.id = wine::profile_id(installed.id);
    profile.name = installed.name.substr(0, 96);
    profile.executable = wine::windows_path(folder, installed.program);
    const std::string program_folder = files::parent(installed.program);
    profile.working_directory = wine::windows_path(folder, program_folder == "/" ? std::string() : program_folder);
    profile.architecture = wine::architecture_of(program);
    if (profile.architecture == wine::Architecture::unknown)
    {
        *error = installed.program + " isn't a Windows program the runner can start.";
        return false;
    }

    std::vector<std::string> arguments;
    std::vector<std::string> catalog_words;
    if (!split_words(game.boot_args, &catalog_words))
        catalog_words.clear();
    arguments.insert(arguments.end(), catalog_words.begin(), catalog_words.end());

    const bool by_path = game.files_how == "flag" || game.files_how == "env";
    if (by_path && installed.game_path.empty())
    {
        *error = "Pick your game file first: " + (game.files_what.empty() ? game.needs : game.files_what);
        return false;
    }
    if (game.files_how == "flag" && !game.files_flag.empty())
    {
        const std::string path = windows_path_of(installed.game_path);
        // "--root=" takes its value joined; a plain flag takes the next word.
        if (game.files_flag.back() == '=')
            arguments.push_back(game.files_flag + path);
        else
        {
            arguments.push_back(game.files_flag);
            arguments.push_back(path);
        }
    }
    if (game.files_how == "env" && !game.files_env.empty())
    {
        if (!wine::allowed_env_name(game.files_env))
        {
            *error = "This recomp reads your copy from the variable " + game.files_env +
                     ", which the runner can't pass to games yet.";
            return false;
        }
        profile.env.emplace_back(game.files_env, windows_path_of(installed.game_path));
    }

    LaunchOptions options;
    if (!parse_launch_options(installed.launch_options, &options, error))
        return false;
    arguments.insert(arguments.end(), options.args.begin(), options.args.end());
    for (const auto &variable : options.env)
    {
        if (!wine::allowed_env_name(variable.first))
        {
            *error = "The runner passes only variables starting with PW_, DXVK_, VKD3D_, MESA_, GALLIUM_, "
                     "ZINK_, RADV_ or VK_ to games; " + variable.first + " isn't one.";
            return false;
        }
        profile.env.push_back(variable);
    }
    for (const std::string &word : arguments)
    {
        if (!profile.arguments.empty())
            profile.arguments += ' ';
        profile.arguments += quote_argument(word);
    }
    *out = profile;
    return true;
}

std::string setup_program(const Installed &installed, const Game &game)
{
    const std::string wanted = lower(files::base_name(game.boot_setup));
    if (wanted.size() < 5 || wanted.compare(wanted.size() - 4, 4, ".exe") != 0)
        return {};
    for (const std::string &program : programs_in(installed.folder))
    {
        if (lower(files::base_name(program)) == wanted)
            return program;
    }
    return {};
}

bool make_setup_profile(const Installed &installed, const Game &game, wine::Profile *out, std::string *error)
{
    const std::string program = setup_program(installed, game);
    if (program.empty())
    {
        *error = "This recomp has no setup program that can run on the PS5.";
        return false;
    }
    Installed setup = installed;
    setup.program = program;
    setup.launch_options.clear();
    Game plain = game;
    plain.boot_args.clear();
    // The setup asks for the player's copy itself (boot.files how = setup).
    plain.files_how.clear();
    if (!make_profile(setup, plain, out, error))
        return false;
    out->id = wine::profile_id(installed.id + "-setup");
    out->name = (installed.name + " setup").substr(0, 96);
    return true;
}

bool ensure_prefix(const std::string &template_folder, const wine::Layout &layout, const Report &report,
                   const std::atomic<bool> &cancel, std::string *error)
{
    const std::string prefix = layout.prefix();
    if (files::is_file(files::join(prefix, "system.reg")))
        return true;
    if (!files::is_file(files::join(template_folder, "system.reg")))
    {
        *error = "The app's Windows template is missing from " + template_folder + ".";
        return false;
    }
    // Copied beside the prefix and renamed into place: a copy cut short is
    // never taken for a prefix. Games already installed in C:\Games stay.
    const std::string fresh = prefix + ".new";
    files::remove_tree(fresh);
    const auto copying = [&](std::int64_t done, std::int64_t total)
    {
        if (report)
            report({Progress::Stage::finish, done, total});
        return !cancel.load();
    };
    if (!files::copy_tree(template_folder, fresh, copying, error))
    {
        files::remove_tree(fresh);
        return false;
    }
    const std::string games = files::join(prefix, "drive_c/Games");
    const std::string fresh_games = files::join(fresh, "drive_c/Games");
    if (files::is_dir(games))
    {
        files::remove_tree(fresh_games);
        if (std::rename(games.c_str(), fresh_games.c_str()) != 0)
        {
            *error = "Can't move the installed games into the new Windows folder.";
            return false;
        }
    }
    files::remove_tree(prefix);
    if (std::rename(fresh.c_str(), prefix.c_str()) != 0)
    {
        *error = "Can't put the Windows folder in place.";
        return false;
    }
    return true;
}

bool write_profile(const wine::Layout &layout, const wine::Profile &profile, std::string *error)
{
    const std::string text = wine::profile_text(profile, error);
    if (text.empty())
        return false;
    files::make_dirs(layout.profiles());
    if (!files::write_atomic(layout.profile_path(profile.id), text))
    {
        *error = "Can't write the game's profile in " + layout.profiles() + ".";
        return false;
    }
    return true;
}

} // namespace rl
