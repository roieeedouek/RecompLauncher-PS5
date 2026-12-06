// RecompLauncher for PS5 - Getting a recomp ready to start in the runner.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/play.hpp"

#include "rl/game_settings.hpp"

#include "rl/files.hpp"

#include <algorithm>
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

namespace
{

// The paths of the game as Windows sees them, and as the console does.
PathContext windows_context(const Installed &installed)
{
    PathContext context;
    context.install = wine::windows_path(files::base_name(installed.folder), "");
    context.data = context.install + "\\recompdata";
    if (!installed.game_path.empty())
        context.inputs.emplace_back("game", windows_path_of(installed.game_path));
    for (const auto &input : installed.input_paths)
    {
        if (!input.second.empty())
            context.inputs.emplace_back(input.first, windows_path_of(input.second));
    }
    return context;
}

PathContext console_context(const Installed &installed)
{
    PathContext context;
    context.install = installed.folder;
    context.data = files::join(installed.folder, "recompdata");
    if (!installed.game_path.empty())
        context.inputs.emplace_back("game", installed.game_path);
    for (const auto &input : installed.input_paths)
    {
        if (!input.second.empty())
            context.inputs.emplace_back(input.first, input.second);
    }
    return context;
}

// The variables every game gets from RecompLauncher (docs/DEVELOPERS.md, start).
std::vector<std::pair<std::string, std::string>> launcher_environment()
{
    return {{"RECOMPLAUNCHER", "1"},
            {"RECOMPLAUNCHER_VERSION", "ps5-0.2"},
            {"RECOMPLAUNCHER_MODE", "bigpicture"},
            {"RECOMPLAUNCHER_PAD", "playstation"}};
}

// Whether text names an input the player didn't pick ({input:id}, or {game}).
bool names_unpicked_input(std::string_view text, const PathContext &context)
{
    std::size_t at = 0;
    while ((at = text.find('{', at)) != std::string_view::npos)
    {
        const std::size_t end = text.find('}', at);
        if (end == std::string_view::npos)
            return false;
        const std::string_view name = text.substr(at + 1, end - at - 1);
        at = end + 1;
        const bool copy = name == "game";
        if (!copy && name.substr(0, 6) != "input:")
            continue;
        const std::string_view id = copy ? std::string_view("game") : name.substr(6);
        const auto picked = [id](const auto &input) { return input.first == id; };
        if (std::none_of(context.inputs.begin(), context.inputs.end(), picked))
            return true;
    }
    return false;
}

// The first input the release requires that the player hasn't picked.
const ManifestInput *missing_input(const Manifest &manifest, const Installed &installed)
{
    for (const ManifestInput &input : manifest.inputs)
    {
        if (!input.optional && input_path(installed, input.id).empty())
            return &input;
    }
    return nullptr;
}

// A release step's arguments: one naming an input the player didn't pick
// (an optional DLC) is left out, as on the desktop (profile.rs, with_inputs).
bool expand_picked(const std::vector<std::string> &list, const PathContext &context, std::vector<std::string> *out,
                   std::string *error)
{
    for (const std::string &item : list)
    {
        if (names_unpicked_input(item, context))
            continue;
        std::string value;
        if (!expand_paths(item, context, &value, error))
            return false;
        out->push_back(value);
    }
    return true;
}

bool expand_all(const std::vector<std::string> &list, const PathContext &context, std::vector<std::string> *out,
                std::string *error)
{
    for (const std::string &item : list)
    {
        std::string value;
        if (!expand_paths(item, context, &value, error))
            return false;
        out->push_back(value);
    }
    return true;
}

} // namespace

bool prepared(const Installed &installed)
{
    Manifest manifest;
    if (!read_manifest(installed.folder, &manifest) || !manifest.prepare.present)
        return true;
    if (manifest.prepare.done.empty())
        return installed.prepared;
    const PathContext context = console_context(installed);
    for (const std::string &done : manifest.prepare.done)
    {
        std::string path;
        std::string error;
        if (!expand_paths(done, context, &path, &error) || !files::exists(path))
            return false;
    }
    return true;
}

std::vector<SettingState> game_settings(const Installed &installed, Manifest *manifest)
{
    if (!read_manifest(installed.folder, manifest))
        return {};
    return current_settings(*manifest, console_context(installed), installed.picks);
}

bool choose_setting(const Installed &installed, const std::string &setting_id, int choice, std::string *error)
{
    Manifest manifest;
    if (!read_manifest(installed.folder, &manifest))
    {
        *error = "Its release has no settings.";
        return false;
    }
    for (const ManifestSetting &setting : manifest.settings)
    {
        if (setting.id != setting_id)
            continue;
        if (!write_setting_choice(manifest, console_context(installed), setting, choice, error))
            return false;
        if (setting.target == "args" && !set_setting_pick(installed, setting_id, choice, error))
            return false;
        const std::string &label = setting.choices[static_cast<std::size_t>(choice)].label;
        *error = setting.label + ": " + label + ".";
        return true;
    }
    *error = "That isn't one of its settings.";
    return false;
}

PlayStep next_step(const Installed &installed)
{
    // A program the player picked plays as it is: no release step first.
    if (!installed.program_choice.empty())
        return PlayStep::play;
    return prepared(installed) ? PlayStep::play : PlayStep::prepare;
}

bool make_plan(const Installed &installed, const Game &game, PlayStep step, PlayPlan *out, std::string *error)
{
    PlayPlan plan;
    Manifest manifest;
    const bool has_manifest = read_manifest(installed.folder, &manifest);
    const PathContext context = windows_context(installed);
    std::string program = installed.program;
    std::vector<std::string> arguments;
    std::vector<std::pair<std::string, std::string>> program_env;
    std::string id = wine::profile_id(installed.id);
    std::string name = installed.name;

    // A program the player picked runs with their launch options and nothing
    // else, as Game Executable does on the desktop.
    const bool chosen = step == PlayStep::play && !installed.program_choice.empty();
    if (chosen)
        program = installed.program_choice;
    const ManifestProgram *from_release = nullptr;
    if (has_manifest && step == PlayStep::prepare && manifest.prepare.present)
        from_release = &manifest.prepare;
    if (has_manifest && step == PlayStep::play && manifest.start.present && !chosen)
        from_release = &manifest.start;
    if (from_release != nullptr)
    {
        const ManifestInput *missing = missing_input(manifest, installed);
        if (missing != nullptr)
        {
            *error = "Pick your file for \"" + (missing->label.empty() ? missing->id : missing->label) + "\" first.";
            return false;
        }
        const std::string found = first_program(from_release->programs, installed.folder);
        if (!found.empty())
            program = found;
        if (!expand_picked(from_release->args, context, &arguments, error))
            return false;
        for (const auto &variable : from_release->env)
        {
            if (names_unpicked_input(variable.second, context))
                continue;
            std::string value;
            if (!expand_paths(variable.second, context, &value, error))
                return false;
            program_env.emplace_back(variable.first, value);
        }
    }
    if (step == PlayStep::prepare)
    {
        id = wine::profile_id(installed.id + "-prepare");
        name = installed.name + " setup";
    }
    if (step == PlayStep::setup)
    {
        program = setup_program(installed, game);
        if (program.empty())
        {
            *error = "This recomp has no setup program that can run on the PS5.";
            return false;
        }
        id = wine::profile_id(installed.id + "-setup");
        name = installed.name + " setup";
    }

    if (step == PlayStep::play && from_release == nullptr && !chosen)
    {
        // No release file: the catalog's boot block says how it starts.
        std::vector<std::string> catalog_words;
        if (split_words(game.boot_args, &catalog_words))
            arguments.insert(arguments.end(), catalog_words.begin(), catalog_words.end());
        const bool by_path = game.files_how == "flag" || game.files_how == "env";
        if (by_path && installed.game_path.empty())
        {
            *error = "Pick your game file first: " + (game.files_what.empty() ? game.needs : game.files_what);
            return false;
        }
        const std::string path = windows_path_of(installed.game_path);
        if (game.files_how == "flag" && !game.files_flag.empty() && game.files_flag.back() == '=')
            arguments.push_back(game.files_flag + path);
        else if (game.files_how == "flag" && !game.files_flag.empty())
            arguments.insert(arguments.end(), {game.files_flag, path});
        if (game.files_how == "env" && !game.files_env.empty())
            program_env.emplace_back(game.files_env, path);
    }

    // The release's settings on the command line, then the player's own
    // launch options, as on the desktop.
    if (step == PlayStep::play && has_manifest && !chosen)
    {
        if (!expand_all(setting_arguments(manifest, installed.picks), context, &arguments, error))
            return false;
    }
    if (step == PlayStep::play)
    {
        LaunchOptions options;
        if (!parse_launch_options(installed.launch_options, &options, error))
            return false;
        arguments.insert(arguments.end(), options.args.begin(), options.args.end());
        program_env.insert(program_env.end(), options.env.begin(), options.env.end());
    }

    wine::Profile &profile = plan.profile;
    profile.id = id;
    profile.name = name.substr(0, 96);
    profile.executable = wine::windows_path(files::base_name(installed.folder), program);
    const std::string program_folder = files::parent(program);
    profile.working_directory =
        wine::windows_path(files::base_name(installed.folder), program_folder == "/" ? std::string() : program_folder);
    profile.thread_scheduling = installed.share_cpu;
    profile.pad_pointer = installed.pad_pointer;
    profile.architecture = wine::architecture_of(files::join(installed.folder, program));
    if (profile.architecture == wine::Architecture::unknown)
    {
        *error = program + " isn't a Windows program the runner can start.";
        return false;
    }
    for (const std::string &word : arguments)
    {
        if (!profile.arguments.empty())
            profile.arguments += ' ';
        profile.arguments += quote_argument(word);
    }
    // The runner's own variables go in the profile; every other one in the
    // prefix's registry, which Wine hands the game when it starts.
    plan.environment = launcher_environment();
    if (has_manifest)
    {
        plan.environment.emplace_back("RECOMPLAUNCHER_DATA", context.data);
        plan.make_folder = files::join(installed.folder, "recompdata");
    }
    for (const auto &variable : program_env)
    {
        if (wine::allowed_env_name(variable.first) && profile.env.size() < 5)
            profile.env.push_back(variable);
        else
            plan.environment.push_back(variable);
    }
    *out = plan;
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
