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

// The profile for the game, or false with *error saying what to fix.
bool make_profile(const Installed &installed, const Game &game, wine::Profile *out, std::string *error);

// The recomp's setup program in the install (boot.setup), relative to the
// folder, or empty when it has none the runner can start (a .bat or .cmd
// starts other programs, which the console's Wine doesn't).
std::string setup_program(const Installed &installed, const Game &game);

// The profile that runs the setup program, as "<id>-setup".
bool make_setup_profile(const Installed &installed, const Game &game, wine::Profile *out, std::string *error);

// Copies the template prefix into place the first time (Windows for the
// recomps); a no-op when the prefix is already there.
bool ensure_prefix(const std::string &template_folder, const wine::Layout &layout, const Report &report,
                   const std::atomic<bool> &cancel, std::string *error);

// Writes the game's profile where the runner reads it.
bool write_profile(const wine::Layout &layout, const wine::Profile &profile, std::string *error);

} // namespace rl
