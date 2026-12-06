// RecompLauncher for PS5 - Play: launch options, the player's copy, the runner profile.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/files.hpp"
#include "rl/play.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <atomic>
#include <string>

namespace
{

class TempDir
{
  public:
    TempDir()
    {
        char pattern[] = "/tmp/rl-play-XXXXXX";
        path_ = ::mkdtemp(pattern);
    }
    ~TempDir()
    {
        rl::files::remove_tree(path_);
    }
    const std::string &path() const
    {
        return path_;
    }

  private:
    std::string path_;
};

// A folder with a 64-bit "program": enough for the PE check.
rl::Installed installed_in(const TempDir &dir)
{
    std::string pe(0x48, '\0');
    pe[0] = 'M';
    pe[1] = 'Z';
    pe[0x3c] = 0x40;
    pe[0x40] = 'P';
    pe[0x41] = 'E';
    pe[0x44] = static_cast<char>(0x64);
    pe[0x45] = static_cast<char>(0x86);
    const std::string folder = dir.path() + "/Games/PGR4 Recomp";
    EXPECT_TRUE(rl::files::make_dirs(folder + "/bin"));
    EXPECT_TRUE(rl::files::write_atomic(folder + "/bin/pgr4.exe", pe));
    rl::Installed copy;
    copy.id = "pgr4-recomp";
    copy.name = "PGR4 Recomp";
    copy.folder = folder;
    copy.program = "bin/pgr4.exe";
    return copy;
}

TEST(RlPlay, WordsWithoutCommandAreArguments)
{
    rl::LaunchOptions options;
    std::string error;
    ASSERT_TRUE(rl::parse_launch_options("--res=1080 \"two words\"", &options, &error)) << error;
    EXPECT_EQ(options.args, (std::vector<std::string>{"--res=1080", "two words"}));
    EXPECT_TRUE(options.env.empty());
}

TEST(RlPlay, WordsBeforeCommandAreVariables)
{
    rl::LaunchOptions options;
    std::string error;
    ASSERT_TRUE(rl::parse_launch_options("DXVK_HUD=fps %command% --fullscreen", &options, &error)) << error;
    ASSERT_EQ(options.env.size(), 1u);
    EXPECT_EQ(options.env[0].first, "DXVK_HUD");
    EXPECT_EQ(options.args, std::vector<std::string>{"--fullscreen"});
}

TEST(RlPlay, LaunchOptionMistakesAreNamed)
{
    rl::LaunchOptions options;
    std::string error;
    EXPECT_FALSE(rl::parse_launch_options("%command% %command%", &options, &error));
    EXPECT_FALSE(rl::parse_launch_options("--x %command%", &options, &error));
    EXPECT_FALSE(rl::parse_launch_options("RECOMPLAUNCHER_X=1 %command%", &options, &error));
    EXPECT_FALSE(rl::parse_launch_options("\"open", &options, &error));
}

TEST(RlPlay, ConsolePathsAreOnZ)
{
    EXPECT_EQ(rl::windows_path_of("/mnt/usb0/Games/pgr4.iso"), "Z:\\mnt\\usb0\\Games\\pgr4.iso");
}

TEST(RlPlay, ProfileCarriesCatalogArgsTheCopyAndTheOptions)
{
    TempDir dir;
    rl::Installed copy = installed_in(dir);
    copy.game_path = "/mnt/usb0/My Games/pgr4.iso";
    copy.launch_options = "--vsync";
    rl::Game game;
    game.files_how = "flag";
    game.files_flag = "--game_data_root";
    game.boot_args = "--gpu_plugin=xenos";
    rl::PlayPlan plan;
    std::string error;
    ASSERT_TRUE(rl::make_plan(copy, game, rl::PlayStep::play, &plan, &error)) << error;
    const rl::wine::Profile &profile = plan.profile;
    EXPECT_EQ(profile.id, "pgr4-recomp");
    EXPECT_EQ(profile.executable, "C:\\Games\\PGR4 Recomp\\bin\\pgr4.exe");
    EXPECT_EQ(profile.working_directory, "C:\\Games\\PGR4 Recomp\\bin");
    EXPECT_EQ(profile.architecture, rl::wine::Architecture::pe64);
    EXPECT_EQ(profile.arguments,
              "--gpu_plugin=xenos --game_data_root \"Z:\\mnt\\usb0\\My Games\\pgr4.iso\" --vsync");
}

TEST(RlPlay, ProfileWaitsForTheCopy)
{
    TempDir dir;
    rl::Installed copy = installed_in(dir);
    rl::Game game;
    game.files_how = "flag";
    game.files_flag = "--iso=";
    rl::PlayPlan plan;
    std::string error;
    EXPECT_FALSE(rl::make_plan(copy, game, rl::PlayStep::play, &plan, &error));
    copy.game_path = "/data/x.iso";
    ASSERT_TRUE(rl::make_plan(copy, game, rl::PlayStep::play, &plan, &error)) << error;
    EXPECT_EQ(plan.profile.arguments, "--iso=Z:\\data\\x.iso");
}

TEST(RlPlay, OtherVariablesGoThroughTheRegistry)
{
    TempDir dir;
    rl::Installed copy = installed_in(dir);
    copy.launch_options = "MY_GAME=1 DXVK_HUD=fps %command%";
    rl::PlayPlan plan;
    std::string error;
    ASSERT_TRUE(rl::make_plan(copy, rl::Game(), rl::PlayStep::play, &plan, &error)) << error;
    ASSERT_EQ(plan.profile.env.size(), 1u);
    EXPECT_EQ(plan.profile.env[0].first, "DXVK_HUD");
    bool mine = false;
    bool launcher = false;
    for (const auto &variable : plan.environment)
    {
        mine = mine || (variable.first == "MY_GAME" && variable.second == "1");
        launcher = launcher || (variable.first == "RECOMPLAUNCHER" && variable.second == "1");
    }
    EXPECT_TRUE(mine);
    EXPECT_TRUE(launcher);
}

TEST(RlPlay, TemplateGoesInPlaceAndKeepsInstalledGames)
{
    TempDir dir;
    const std::string templ = dir.path() + "/template";
    ASSERT_TRUE(rl::files::make_dirs(templ + "/drive_c/windows/system32"));
    ASSERT_TRUE(rl::files::make_dirs(templ + "/drive_c/users/prospero/Documents"));
    ASSERT_TRUE(rl::files::write_atomic(templ + "/system.reg", "WINE REGISTRY"));
    rl::wine::Layout layout;
    layout.root = dir.path() + "/wine";
    ASSERT_TRUE(rl::files::make_dirs(layout.games() + "/Zelda"));
    ASSERT_TRUE(rl::files::write_atomic(layout.games() + "/Zelda/save.bin", "save"));
    std::atomic<bool> cancel{false};
    std::string error;
    ASSERT_TRUE(rl::ensure_prefix(templ, layout, {}, cancel, &error)) << error;
    EXPECT_TRUE(rl::files::is_file(layout.prefix() + "/system.reg"));
    EXPECT_TRUE(rl::files::is_dir(layout.prefix() + "/drive_c/users/prospero/Documents"));
    EXPECT_TRUE(rl::files::is_file(layout.games() + "/Zelda/save.bin"));
    // Already there: nothing is copied again.
    ASSERT_TRUE(rl::files::write_atomic(templ + "/system.reg", "CHANGED"));
    ASSERT_TRUE(rl::ensure_prefix(templ, layout, {}, cancel, &error));
    std::string text;
    ASSERT_TRUE(rl::files::read_file(layout.prefix() + "/system.reg", &text));
    EXPECT_EQ(text, "WINE REGISTRY");
}

} // namespace

namespace
{

TEST(RlPlay, SetupRunsTheRecompsOwnExeOnly)
{
    TempDir dir;
    rl::Installed copy = installed_in(dir);
    rl::Game game;
    game.boot_setup = "PGR4.EXE";
    EXPECT_EQ(rl::setup_program(copy, game), "bin/pgr4.exe");
    rl::PlayPlan plan;
    std::string error;
    ASSERT_TRUE(rl::make_plan(copy, game, rl::PlayStep::setup, &plan, &error)) << error;
    EXPECT_EQ(plan.profile.id, "pgr4-recomp-setup");
    game.boot_setup = "Install.bat";
    EXPECT_EQ(rl::setup_program(copy, game), "");
}

// Earthworm Jim HD's file, cut down: an input, prepare and start.
constexpr const char *kManifest = R"({
  "format": 1,
  "inputs": [{"id": "game", "label": "Your package.", "formats": [{"type": "file"}]}],
  "prepare": {"program": ["ewj.exe", "EWJ.AppImage"], "args": ["--prepare", "--game={input:game}"],
              "done": ["{data}/ewj.prepared"], "label": "Your game"},
  "start": {"program": ["ewj.exe"], "args": ["--play"]}
})";

rl::Installed release_with_manifest(const TempDir &dir)
{
    rl::Installed copy = installed_in(dir);
    rl::files::write_atomic(copy.folder + "/ewj.exe", [] {
        std::string pe(0x48, '\0');
        pe[0] = 'M';
        pe[1] = 'Z';
        pe[0x3c] = 0x40;
        pe[0x40] = 'P';
        pe[0x41] = 'E';
        pe[0x44] = static_cast<char>(0x64);
        pe[0x45] = static_cast<char>(0x86);
        return pe;
    }());
    EXPECT_TRUE(rl::files::write_atomic(copy.folder + "/recomplauncher.json", kManifest));
    copy.id = "ewj";
    return copy;
}

TEST(RlPlay, ReleaseFileNeedsItsCopyThenPreparesThenPlays)
{
    TempDir dir;
    rl::Installed copy = release_with_manifest(dir);
    rl::Game game;
    EXPECT_TRUE(rl::needs_game_file(copy, game));
    copy.game_path = "/data/jim/584109E2/000D0000/8510D3A1";
    EXPECT_FALSE(rl::needs_game_file(copy, game));
    EXPECT_EQ(rl::next_step(copy), rl::PlayStep::prepare);

    rl::PlayPlan plan;
    std::string error;
    ASSERT_TRUE(rl::make_plan(copy, game, rl::PlayStep::prepare, &plan, &error)) << error;
    EXPECT_EQ(plan.profile.id, "ewj-prepare");
    EXPECT_EQ(plan.profile.executable, "C:\\Games\\PGR4 Recomp\\ewj.exe");
    EXPECT_EQ(plan.profile.arguments, "--prepare --game=Z:\\data\\jim\\584109E2\\000D0000\\8510D3A1");
    bool data = false;
    for (const auto &variable : plan.environment)
        data = data || (variable.first == "RECOMPLAUNCHER_DATA" && variable.second == "C:\\Games\\PGR4 Recomp\\recompdata");
    EXPECT_TRUE(data);

    ASSERT_TRUE(rl::files::make_dirs(copy.folder + "/recompdata"));
    ASSERT_TRUE(rl::files::write_atomic(copy.folder + "/recompdata/ewj.prepared", ""));
    EXPECT_EQ(rl::next_step(copy), rl::PlayStep::play);
    ASSERT_TRUE(rl::make_plan(copy, game, rl::PlayStep::play, &plan, &error)) << error;
    EXPECT_EQ(plan.profile.id, "ewj");
    EXPECT_EQ(plan.profile.arguments, "--play");
}

TEST(RlPlay, AChosenProgramRunsWithOnlyTheLaunchOptions)
{
    TempDir dir;
    rl::Installed copy = release_with_manifest(dir);
    copy.program_choice = "bin/pgr4.exe";
    copy.launch_options = "--gpu.driver=vulkan";
    EXPECT_EQ(rl::next_step(copy), rl::PlayStep::play);
    rl::PlayPlan plan;
    std::string error;
    ASSERT_TRUE(rl::make_plan(copy, rl::Game(), rl::PlayStep::play, &plan, &error)) << error;
    EXPECT_EQ(plan.profile.executable, "C:\\Games\\PGR4 Recomp\\bin\\pgr4.exe");
    EXPECT_EQ(plan.profile.arguments, "--gpu.driver=vulkan");
    bool data = false;
    for (const auto &variable : plan.environment)
        data = data || variable.first == "RECOMPLAUNCHER_DATA";
    EXPECT_TRUE(data);
}

TEST(RlPlay, PathsTheConsoleHasNoCounterpartForAreNamed)
{
    rl::PathContext context;
    context.install = "C:\\Games\\X";
    std::string out;
    std::string error;
    EXPECT_FALSE(rl::expand_paths("{documents}/x", context, &out, &error));
    EXPECT_NE(error.find("{documents}"), std::string::npos);
    EXPECT_FALSE(rl::expand_paths("{input:disc2}", context, &out, &error));
    ASSERT_TRUE(rl::expand_paths("{install}\\a", context, &out, &error));
    EXPECT_EQ(out, "C:\\Games\\X\\a");
}

TEST(RlPlay, PrefixVariablesReplaceTheLastGamesOnes)
{
    TempDir dir;
    const std::string reg = "WINE REGISTRY Version 2\n\n[Environment] 17\n#time=1\n\"TEMP\"=\"C:\\\\t\"\n\n[Keyboard] 1\n\"1\"=\"x\"\n";
    ASSERT_TRUE(rl::files::write_atomic(dir.path() + "/user.reg", reg));
    std::string error;
    ASSERT_TRUE(rl::wine::set_prefix_environment(dir.path(), {{"DHD_ISO", "Z:\\a b.iso"}}, &error)) << error;
    ASSERT_TRUE(rl::wine::set_prefix_environment(dir.path(), {{"RECOMPLAUNCHER_DATA", "C:\\d"}}, &error)) << error;
    std::string text;
    ASSERT_TRUE(rl::files::read_file(dir.path() + "/user.reg", &text));
    EXPECT_EQ(text.find("DHD_ISO"), std::string::npos);
    EXPECT_NE(text.find("[Environment] 17\n#time=1\n\"RECOMPLAUNCHER_DATA\"=\"C:\\\\d\"\n\"TEMP\""), std::string::npos);
    EXPECT_NE(text.find("[Keyboard] 1\n\"1\"=\"x\""), std::string::npos);
}

} // namespace

TEST(RlPlay, TheOlderGameBlockReadsAsTheGameInput)
{
    rl::Manifest manifest;
    std::string error;
    const char *text = R"({"game": {"kind": "folder", "label": "Your dump folder."}})";
    ASSERT_TRUE(rl::parse_manifest(text, &manifest, &error)) << error;
    ASSERT_EQ(manifest.inputs.size(), 1u);
    EXPECT_EQ(manifest.inputs[0].id, "game");
    EXPECT_TRUE(manifest.inputs[0].folders);
    EXPECT_FALSE(manifest.inputs[0].files);
}

TEST(RlPlay, GameFillsInAsThePlayersCopy)
{
    rl::PathContext context;
    context.inputs.emplace_back("game", "Z:\\data\\dump");
    std::string out;
    std::string error;
    ASSERT_TRUE(rl::expand_paths("--game={game}", context, &out, &error)) << error;
    EXPECT_EQ(out, "--game=Z:\\data\\dump");
}

namespace
{

// A Switch recomp's setup, cut down: the game, its update and keys are
// required, the DLC is optional.
constexpr const char *kInputsManifest = R"({
  "format": 1,
  "inputs": [
    {"id": "game", "label": "Your base game", "formats": [{"type": "file", "extensions": ["nsp"]}]},
    {"id": "update", "label": "Its update", "role": "update", "formats": [{"type": "file", "extensions": ["nsp"]}]},
    {"id": "keys", "label": "prod.keys", "role": "key", "formats": [{"type": "file", "extensions": ["keys"]}]},
    {"id": "dlc1", "label": "The DLC", "role": "dlc", "optional": true,
     "formats": [{"type": "file", "extensions": ["nsp"]}]}
  ],
  "prepare": {"program": ["ewj.exe"],
              "args": ["--base={input:game}", "--update={input:update}", "--keys={input:keys}", "--dlc={input:dlc1}"],
              "done": ["{data}/built"]},
  "start": {"program": ["ewj.exe"], "args": ["--play"]}
})";

rl::Installed release_with_inputs(const TempDir &dir)
{
    rl::Installed copy = release_with_manifest(dir);
    EXPECT_TRUE(rl::files::write_atomic(copy.folder + "/recomplauncher.json", kInputsManifest));
    copy.game_path = "/data/roms/base.nsp";
    return copy;
}

} // namespace

TEST(RlPlay, ARequiredInputNotPickedIsNamed)
{
    TempDir dir;
    rl::Installed copy = release_with_inputs(dir);
    copy.input_paths["keys"] = "/data/keys/prod.keys";
    EXPECT_TRUE(rl::needs_game_file(copy, rl::Game()));
    rl::PlayPlan plan;
    std::string error;
    EXPECT_FALSE(rl::make_plan(copy, rl::Game(), rl::PlayStep::prepare, &plan, &error));
    EXPECT_EQ(error, "Pick your file for \"Its update\" first.");
}

TEST(RlPlay, AnOptionalInputNotPickedLeavesItsArgumentOut)
{
    TempDir dir;
    rl::Installed copy = release_with_inputs(dir);
    copy.input_paths["update"] = "/data/roms/update.nsp";
    copy.input_paths["keys"] = "/data/keys/prod.keys";
    EXPECT_FALSE(rl::needs_game_file(copy, rl::Game()));
    rl::PlayPlan plan;
    std::string error;
    ASSERT_TRUE(rl::make_plan(copy, rl::Game(), rl::PlayStep::prepare, &plan, &error)) << error;
    EXPECT_EQ(plan.profile.arguments,
              "--base=Z:\\data\\roms\\base.nsp --update=Z:\\data\\roms\\update.nsp --keys=Z:\\data\\keys\\prod.keys");
}

TEST(RlPlay, APickedOptionalInputFillsIn)
{
    TempDir dir;
    rl::Installed copy = release_with_inputs(dir);
    copy.input_paths["update"] = "/data/roms/update.nsp";
    copy.input_paths["keys"] = "/data/keys/prod.keys";
    copy.input_paths["dlc1"] = "/data/roms/dlc.nsp";
    rl::PlayPlan plan;
    std::string error;
    ASSERT_TRUE(rl::make_plan(copy, rl::Game(), rl::PlayStep::prepare, &plan, &error)) << error;
    EXPECT_NE(plan.profile.arguments.find("--dlc=Z:\\data\\roms\\dlc.nsp"), std::string::npos);
}

TEST(RlPlay, AnInputsPathIsKeptWithTheGame)
{
    TempDir dir;
    const rl::Installed copy = release_with_inputs(dir);
    std::string error;
    ASSERT_TRUE(rl::set_input_path(copy, "update", "/data/roms/update.nsp", &error)) << error;
    std::string marker;
    ASSERT_TRUE(rl::files::read_file(copy.folder + "/.recomplauncher.json", &marker));
    EXPECT_NE(marker.find("\"input_paths\": {\"update\": \"/data/roms/update.nsp\"}"), std::string::npos);
}
