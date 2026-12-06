// RecompLauncher for PS5 - The settings a release lists in recomplauncher.json.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/game_settings.hpp"

#include "rl/files.hpp"
#include "rl/settings_file.hpp"

namespace rl
{

namespace
{

const ManifestConfig *config_by_id(const Manifest &manifest, std::string_view id)
{
    for (const ManifestConfig &config : manifest.config)
    {
        if (config.id == id)
            return &config;
    }
    return nullptr;
}

bool editable_format(std::string_view format)
{
    return format == "toml" || format == "ini";
}

const std::string *value_in(const KeyValues &list, std::string_view key)
{
    for (const auto &pair : list)
    {
        if (pair.first == key)
            return &pair.second;
    }
    return nullptr;
}

// A key's value for a setting: from the file, else the game's own default.
std::string value_for(const SettingsFile &file, const ManifestSetting &setting, const std::string &key)
{
    std::string value;
    if (file.get(key, &value))
        return value;
    const std::string *fallback = value_in(setting.defaults, key);
    return fallback != nullptr ? *fallback : std::string();
}

// The default any setting gives a key (a "when" may test another setting's).
const std::string *default_of(const Manifest &manifest, const std::string &key)
{
    for (const ManifestSetting &setting : manifest.settings)
    {
        const std::string *value = value_in(setting.defaults, key);
        if (value != nullptr)
            return value;
    }
    return nullptr;
}

bool choice_matches(const ManifestChoice &choice, const SettingsFile &file, const ManifestSetting &setting)
{
    for (const auto &pair : choice.set)
    {
        if (!same_setting_value(value_for(file, setting, pair.first), pair.second))
            return false;
    }
    return true;
}

bool choice_is_default(const ManifestChoice &choice, const ManifestSetting &setting)
{
    for (const auto &pair : choice.set)
    {
        const std::string *fallback = value_in(setting.defaults, pair.first);
        if (fallback == nullptr || !same_setting_value(*fallback, pair.second))
            return false;
    }
    return true;
}

// Written by the game in its own way ("1.0" for "1"): matched loosely, and
// when no choice matches, the one with the game's defaults.
int shown_choice(const ManifestSetting &setting, const SettingsFile &file)
{
    const int count = static_cast<int>(setting.choices.size());
    for (int i = 0; i < count; ++i)
    {
        if (choice_matches(setting.choices[static_cast<std::size_t>(i)], file, setting))
            return i;
    }
    for (int i = 0; i < count; ++i)
    {
        if (choice_is_default(setting.choices[static_cast<std::size_t>(i)], setting))
            return i;
    }
    return 0;
}

bool setting_applies(const Manifest &manifest, const ManifestSetting &setting, const SettingsFile &file)
{
    for (const auto &pair : setting.when)
    {
        if (same_setting_value(value_for(file, setting, pair.first), pair.second))
            continue;
        std::string written;
        const std::string *fallback = default_of(manifest, pair.first);
        const bool unwritten = !file.get(pair.first, &written);
        if (unwritten && fallback != nullptr && same_setting_value(*fallback, pair.second))
            continue;
        return false;
    }
    return true;
}

} // namespace

std::string settings_file_path(const Manifest &manifest, std::string_view config_id, const PathContext &console)
{
    const ManifestConfig *config = config_by_id(manifest, config_id);
    if (config == nullptr)
        return {};
    for (const ManifestPlace &place : config->file)
    {
        std::string condition;
        std::string error;
        const bool checked = !place.only_if.empty();
        if (checked && (!expand_paths(place.only_if, console, &condition, &error) || !files::exists(condition)))
            continue;
        std::string path;
        if (expand_paths(place.path, console, &path, &error))
            return path;
    }
    return {};
}

std::vector<SettingState> current_settings(const Manifest &manifest, const PathContext &console,
                                           const SettingPicks &picks)
{
    std::map<std::string, SettingsFile> files;
    std::vector<SettingState> states;
    for (const ManifestSetting &setting : manifest.settings)
    {
        SettingState state;
        if (setting.target == "args")
        {
            const auto pick = picks.find(setting.id);
            const bool known = pick != picks.end() && pick->second >= 0 &&
                               pick->second < static_cast<int>(setting.choices.size());
            state.choice = known ? pick->second : 0;
            states.push_back(state);
            continue;
        }
        const ManifestConfig *config = config_by_id(manifest, setting.target);
        const std::string path = settings_file_path(manifest, setting.target, console);
        if (config == nullptr || !editable_format(config->format) || path.empty())
        {
            state.editable = false;
            states.push_back(state);
            continue;
        }
        auto file = files.find(setting.target);
        if (file == files.end())
            file = files.emplace(setting.target, SettingsFile::open(path, config->format)).first;
        state.choice = shown_choice(setting, file->second);
        state.applies = setting_applies(manifest, setting, file->second);
        states.push_back(state);
    }
    return states;
}

bool write_setting_choice(const Manifest &manifest, const PathContext &console, const ManifestSetting &setting,
                          int choice, std::string *error)
{
    if (choice < 0 || choice >= static_cast<int>(setting.choices.size()))
    {
        *error = "That isn't one of its choices.";
        return false;
    }
    if (setting.target == "args")
        return true;
    const ManifestConfig *config = config_by_id(manifest, setting.target);
    const std::string path = settings_file_path(manifest, setting.target, console);
    if (config == nullptr || !editable_format(config->format) || path.empty())
    {
        *error = "Its settings file couldn't be found.";
        return false;
    }
    SettingsFile file = SettingsFile::open(path, config->format);
    for (const auto &pair : setting.choices[static_cast<std::size_t>(choice)].set)
        file.set(pair.first, pair.second);
    return file.save(error);
}

std::vector<std::string> setting_arguments(const Manifest &manifest, const SettingPicks &picks)
{
    std::vector<std::string> args;
    for (const ManifestSetting &setting : manifest.settings)
    {
        if (setting.target != "args")
            continue;
        const auto pick = picks.find(setting.id);
        if (pick == picks.end() || pick->second < 0 || pick->second >= static_cast<int>(setting.choices.size()))
            continue;
        const ManifestChoice &choice = setting.choices[static_cast<std::size_t>(pick->second)];
        args.insert(args.end(), choice.args.begin(), choice.args.end());
    }
    return args;
}

} // namespace rl
