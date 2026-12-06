// RecompLauncher for PS5 - Getting a recomp ready to start in the runner.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Play writes the game's profile for the runner (rl/wine.hpp) from three
// things, in this order, as the desktop launcher builds a game's command:
//   1. what the catalog says the recomp always gets (boot.args);
//   2. the player's copy, the way boot.files says the recomp reads it
//      (how = flag: "<flag> <path>"; how = env: a variable);
//   3. the player's launch options, read the way Steam reads them.
// Then the app restarts its title into the runner with "profile=<id>".

#pragma once

#include "rl/catalog.hpp"
#include "rl/install.hpp"
#include "rl/manifest.hpp"
#include "rl/wine.hpp"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rl
{

// The player's launch options, as the desktop's launch_options.rs reads them:
// without %command%, every word is an argument; with it, the words before
// set variables (NAME=value) and the words after are arguments.
struct LaunchOptions
{
    std::vector<std::pair<std::string, std::string>> env;
    std::vector<std::string> args;
};
bool parse_launch_options(std::string_view text, LaunchOptions *out, std::string *error);

// Words split at spaces and tabs, double quotes grouping (the quotes are
// dropped). false for an unclosed quote.
bool split_words(std::string_view text, std::vector<std::string> *out);

// One argument for the runner's arguments line: quoted when it has a space.
std::string quote_argument(std::string_view word);

// A console path as the game sees it in Wine: Z:\ is the console's root.
std::string windows_path_of(std::string_view console_path);

// What Play runs: the runner's profile, and the variables the game starts
// with that the profile can't carry (set in the prefix's registry).
struct PlayPlan
{
    wine::Profile profile;
    std::vector<std::pair<std::string, std::string>> environment;
    // A folder to make before it starts ({data}, when the release has a file).
    std::string make_folder;
};

enum class PlayStep
{
    play,    // the game itself
    prepare, // the release's own prepare step (recomplauncher.json)
    setup,   // the catalog's setup program (boot.setup)
};

// The step Play takes now: the release's prepare step until its done files
// are there, then the game.
PlayStep next_step(const Installed &installed);

// Whether the release's prepare step has finished (or it has none).
bool prepared(const Installed &installed);

// The plan for a step, or false with *error saying what to fix.
// The release's settings and the choice each is on, for the game page; empty
// when its release has no recomplauncher.json.
std::vector<SettingState> game_settings(const Installed &installed, Manifest *manifest);
// Puts a setting on a choice: written into its file, or remembered for the
// command line. On success *message says what changed.
bool choose_setting(const Installed &installed, const std::string &setting_id, int choice, std::string *message);

bool make_plan(const Installed &installed, const Game &game, PlayStep step, PlayPlan *out, std::string *error);

// The recomp's setup program in the install (boot.setup), relative to the
// folder, or empty when it has none the runner can start (a .bat or .cmd
// starts other programs, which the console's Wine doesn't).
std::string setup_program(const Installed &installed, const Game &game);

// Copies the template prefix into place the first time (Windows for the
// recomps); a no-op when the prefix is already there.
bool ensure_prefix(const std::string &template_folder, const wine::Layout &layout, const Report &report,
                   const std::atomic<bool> &cancel, std::string *error);

// Writes the game's profile where the runner reads it.
bool write_profile(const wine::Layout &layout, const wine::Profile &profile, std::string *error);

} // namespace rl
