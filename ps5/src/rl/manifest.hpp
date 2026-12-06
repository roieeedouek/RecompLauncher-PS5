// RecompLauncher for PS5 - A release's own recomplauncher.json.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A recomp that ships recomplauncher.json at the top of its release says how
// it is set up and started (docs/DEVELOPERS.md): the player's copy (inputs),
// its own setup step (prepare, which unpacks the game or builds shaders) and
// how Play starts it (start). The desktop launcher reads the same file; this
// reads the part the PS5 can do: Windows programs, paths in {install},
// {data} and {input:<id>}.

#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rl
{

struct ManifestInput
{
    std::string id;
    std::string label;
    std::string help;
    bool files = true;    // a file can be picked
    bool folders = false; // a folder can be picked
    bool optional = false;
};

struct ManifestProgram
{
    std::vector<std::string> programs; // tried in order: the first .exe that exists runs
    std::vector<std::string> args;
    std::vector<std::pair<std::string, std::string>> env;
    std::vector<std::string> done; // prepare: the files that say it finished
    std::string label;
    bool present = false;
};

using KeyValues = std::vector<std::pair<std::string, std::string>>;

// A settings file the game reads (config): where it is, the first place
// whose "if" path exists, or that has none.
struct ManifestPlace
{
    std::string path;
    std::string only_if;
};

struct ManifestConfig
{
    std::string id = "main";
    std::string format; // "toml" or "ini" (the PS5 doesn't edit "json" files yet)
    std::vector<ManifestPlace> file;
};

struct ManifestChoice
{
    std::string label;
    KeyValues set;                 // the keys it writes, for a setting in a file
    std::vector<std::string> args; // for a setting on the command line
};

// A row the player changes (settings). Sliders and key bindings aren't read
// yet: a setting made of those isn't listed.
struct ManifestSetting
{
    std::string id;
    std::string label;
    std::string help;
    std::string target = "main"; // "in": a config id, or "args"
    std::string group;
    bool advanced = false;
    std::vector<ManifestChoice> choices;
    KeyValues defaults; // the game's own values for keys its file doesn't have yet
    KeyValues when;     // greyed out unless these keys have these values
};

struct Manifest
{
    std::vector<ManifestInput> inputs;
    ManifestProgram prepare;
    ManifestProgram start;
    std::vector<ManifestConfig> config;
    std::vector<ManifestSetting> settings;
};

// Reads <install>/recomplauncher.json; false when the release has none or it
// can't be read (the catalog's boot block is used then).
bool read_manifest(const std::string &install_folder, Manifest *out);
bool parse_manifest(std::string_view text, Manifest *out, std::string *error);

// What the paths stand for, in the form the place they go needs.
struct PathContext
{
    std::string install;                                     // the game's folder
    std::string data;                                        // {install}/recompdata
    std::vector<std::pair<std::string, std::string>> inputs; // id -> the player's pick
};

// Fills {install}, {data} and {input:<id>} in. false with *error naming a
// placeholder that can't be filled (an input not picked, a folder the PS5
// has no counterpart for).
bool expand_paths(std::string_view text, const PathContext &context, std::string *out, std::string *error);

// The first program of the list that exists in the install folder and is a
// Windows program, relative to the folder; empty when none is.
std::string first_program(const std::vector<std::string> &programs, const std::string &install_folder);

} // namespace rl
