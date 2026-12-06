// RecompLauncher for PS5 - A release's own recomplauncher.json.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/manifest.hpp"

#include "rl/catalog.hpp"
#include "rl/files.hpp"
#include "rl/json.hpp"

#include <algorithm>

namespace rl
{

namespace
{

std::vector<std::string> strings_of(const json::Value &value)
{
    std::vector<std::string> out;
    if (value.is_string())
        out.emplace_back(value.str());
    for (const json::Value &item : value.items())
    {
        if (item.is_string())
            out.emplace_back(item.str());
    }
    return out;
}

ManifestProgram program_of(const json::Value &value)
{
    ManifestProgram program;
    if (!value.is_object())
        return program;
    program.present = true;
    program.programs = strings_of(value["program"]);
    program.args = strings_of(value["args"]);
    program.done = strings_of(value["done"]);
    program.label = value["label"].str();
    for (const auto &member : value["env"].members())
    {
        if (member.second.is_string())
            program.env.emplace_back(member.first, std::string(member.second.str()));
    }
    return program;
}

KeyValues key_values_of(const json::Value &value)
{
    KeyValues out;
    for (const auto &member : value.members())
    {
        if (member.second.is_string())
            out.emplace_back(member.first, std::string(member.second.str()));
    }
    return out;
}

ManifestConfig config_of(const json::Value &value)
{
    ManifestConfig config;
    if (value["id"].is_string())
        config.id = value["id"].str();
    config.format = value["format"].str();
    for (const json::Value &place : value["file"].items())
    {
        if (place["path"].is_string())
            config.file.push_back({std::string(place["path"].str()), std::string(place["if"].str())});
    }
    return config;
}

ManifestSetting setting_of(const json::Value &value)
{
    ManifestSetting setting;
    setting.id = value["id"].str();
    setting.label = value["label"].str();
    setting.help = value["help"].str();
    if (value["in"].is_string())
        setting.target = value["in"].str();
    setting.group = value["group"].str();
    setting.advanced = value["advanced"].boolean();
    setting.defaults = key_values_of(value["defaults"]);
    setting.when = key_values_of(value["when"]);
    for (const json::Value &item : value["choices"].items())
    {
        ManifestChoice choice;
        choice.label = item["label"].str();
        choice.set = key_values_of(item["set"]);
        choice.args = strings_of(item["args"]);
        setting.choices.push_back(choice);
    }
    return setting;
}

} // namespace

bool parse_manifest(std::string_view text, Manifest *out, std::string *error)
{
    *out = Manifest();
    json::Value root;
    if (!json::parse(text, &root, error))
        return false;
    if (!root.is_object())
    {
        *error = "recomplauncher.json isn't an object";
        return false;
    }
    for (const json::Value &item : root["inputs"].items())
    {
        ManifestInput input;
        input.id = item["id"].str();
        if (input.id.empty())
            continue;
        input.label = item["label"].str();
        input.help = item["help"].str();
        input.optional = item["optional"].boolean();
        const json::Value &formats = item["formats"];
        if (formats.size() > 0)
        {
            input.files = false;
            for (const json::Value &format : formats.items())
            {
                input.files = input.files || format["type"].str() == "file";
                input.folders = input.folders || format["type"].str() == "folder";
            }
        }
        out->inputs.push_back(input);
    }
    // A file from before inputs writes the copy as "game" (kind, label): it
    // still reads, as the input "game", as it does on the desktop until
    // RecompLauncher 1.0 (docs/DEVELOPERS.md).
    const json::Value &old_copy = root["game"];
    const bool has_game_input =
        std::any_of(out->inputs.begin(), out->inputs.end(), [](const ManifestInput &input) { return input.id == "game"; });
    if (old_copy.is_object() && !has_game_input)
    {
        ManifestInput input;
        input.id = "game";
        input.label = old_copy["label"].str();
        const std::string_view kind = old_copy["kind"].str();
        input.folders = kind == "folder" || kind == "iso_or_folder";
        input.files = kind != "folder";
        out->inputs.push_back(input);
    }
    out->prepare = program_of(root["prepare"]);
    out->start = program_of(root["start"]);
    for (const json::Value &item : root["config"].items())
        out->config.push_back(config_of(item));
    for (const json::Value &item : root["settings"].items())
    {
        ManifestSetting setting = setting_of(item);
        if (!setting.id.empty() && !setting.choices.empty())
            out->settings.push_back(setting);
    }
    return true;
}

bool read_manifest(const std::string &install_folder, Manifest *out)
{
    std::string text;
    if (!files::read_file(files::join(install_folder, "recomplauncher.json"), &text, 1 << 20))
        return false;
    std::string error;
    return parse_manifest(text, out, &error);
}

bool expand_paths(std::string_view text, const PathContext &context, std::string *out, std::string *error)
{
    out->clear();
    std::size_t at = 0;
    while (at < text.size())
    {
        const std::size_t open = text.find('{', at);
        if (open == std::string_view::npos)
        {
            out->append(text.substr(at));
            break;
        }
        const std::size_t close = text.find('}', open);
        if (close == std::string_view::npos)
        {
            out->append(text.substr(at));
            break;
        }
        out->append(text.substr(at, open - at));
        const std::string_view name = text.substr(open + 1, close - open - 1);
        at = close + 1;
        if (name == "install")
        {
            out->append(context.install);
            continue;
        }
        if (name == "data")
        {
            out->append(context.data);
            continue;
        }
        // {game} is the older name for {input:game}, the player's copy.
        const bool copy = name == "game";
        if (copy || name.substr(0, 6) == "input:")
        {
            const std::string_view id = copy ? std::string_view("game") : name.substr(6);
            bool found = false;
            for (const auto &input : context.inputs)
            {
                if (input.first != id)
                    continue;
                out->append(input.second);
                found = true;
                break;
            }
            if (!found)
            {
                *error = "Pick your file for \"" + std::string(id) + "\" first.";
                return false;
            }
            continue;
        }
        if (name == "pad")
        {
            out->append("playstation");
            continue;
        }
        *error = "This recomp's setup uses {" + std::string(name) + "}, which the PS5 version doesn't have.";
        return false;
    }
    return true;
}

std::string first_program(const std::vector<std::string> &programs, const std::string &install_folder)
{
    for (const std::string &program : programs)
    {
        const std::string name = lower(program);
        const bool windows = name.size() > 4 && name.compare(name.size() - 4, 4, ".exe") == 0;
        if (windows && files::is_file(files::join(install_folder, program)))
            return program;
    }
    return {};
}

} // namespace rl
