// RecompLauncher for PS5 - A release's own recomplauncher.json.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/manifest.hpp"

#include "rl/catalog.hpp"
#include "rl/files.hpp"
#include "rl/json.hpp"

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
    out->prepare = program_of(root["prepare"]);
    out->start = program_of(root["start"]);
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
        if (name.substr(0, 6) == "input:")
        {
            const std::string_view id = name.substr(6);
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
