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
    rl::wine::Profile profile;
    std::string error;
    ASSERT_TRUE(rl::make_profile(copy, game, &profile, &error)) << error;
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
    rl::wine::Profile profile;
    std::string error;
    EXPECT_FALSE(rl::make_profile(copy, game, &profile, &error));
    copy.game_path = "/data/x.iso";
    ASSERT_TRUE(rl::make_profile(copy, game, &profile, &error)) << error;
    EXPECT_EQ(profile.arguments, "--iso=Z:\\data\\x.iso");
}

TEST(RlPlay, VariablesTheRunnerCantPassAreRefused)
{
    TempDir dir;
    rl::Installed copy = installed_in(dir);
    copy.launch_options = "MY_GAME=1 %command%";
    rl::wine::Profile profile;
    std::string error;
    EXPECT_FALSE(rl::make_profile(copy, rl::Game(), &profile, &error));
    EXPECT_NE(error.find("MY_GAME"), std::string::npos);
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
    rl::wine::Profile profile;
    std::string error;
    ASSERT_TRUE(rl::make_setup_profile(copy, game, &profile, &error)) << error;
    EXPECT_EQ(profile.id, "pgr4-recomp-setup");
    game.boot_setup = "Install.bat";
    EXPECT_EQ(rl::setup_program(copy, game), "");
}

} // namespace
