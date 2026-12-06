// RecompLauncher for PS5 - Handoff-to-Playden tests (no network).
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/art.hpp"
#include "rl/files.hpp"
#include "rl/install.hpp"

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
        char pattern[] = "/tmp/rl-install-XXXXXX";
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

rl::Game named(const std::string &name)
{
    rl::Game game;
    game.id = "some-id";
    game.name = name;
    return game;
}

void write_marker(const std::string &folder, const std::string &id, const std::string &version)
{
    ASSERT_TRUE(rl::files::make_dirs(folder));
    const std::string json = "{\"id\": \"" + id + "\", \"version\": \"" + version +
                             "\", \"game_files\": [\"rom.z64\"], \"launch_options\": \"--x\"}";
    ASSERT_TRUE(rl::files::write_atomic(folder + "/.recomplauncher.json", json));
}

TEST(RlInstall, FolderNamesArePlainAscii)
{
    EXPECT_EQ(rl::folder_name(named("Zelda 64: Recompiled")), "Zelda 64 Recompiled");
    EXPECT_EQ(rl::folder_name(named("Pok\xC3\xA9mon Wilds")), "Pok mon Wilds");
    EXPECT_EQ(rl::folder_name(named("Sonic & Knuckles (PC)")), "Sonic & Knuckles (PC)");
}

TEST(RlInstall, FolderNamesNeverEndInADotOrSpace)
{
    EXPECT_EQ(rl::folder_name(named("Game v1.")), "Game v1");
    EXPECT_EQ(rl::folder_name(named("\xE3\x82\xB2\xE3\x83\xBC\xE3\x83\xA0")), "some-id");
    EXPECT_EQ(rl::folder_name(named("...")), "some-id");
}

TEST(RlInstall, ChoosesTheCatalogsProgram)
{
    rl::Game game;
    game.start = "soh.exe";
    EXPECT_EQ(rl::choose_program({"ZAPD.exe", "bin/SOH.EXE"}, game), "bin/SOH.EXE");
}

TEST(RlInstall, LeavesToolsOutWhenGuessing)
{
    rl::Game game;
    EXPECT_EQ(rl::choose_program({"unins000.exe", "vc_redist.x64.exe", "Game.exe"}, game), "Game.exe");
    EXPECT_EQ(rl::choose_program({"bin/deep/Helper.exe", "Main.exe"}, game), "Main.exe");
    EXPECT_EQ(rl::choose_program({"setup.exe"}, game), "setup.exe");
}

TEST(RlInstall, ScanReadsWhatThePlayerSetUp)
{
    TempDir dir;
    rl::Places places;
    places.games_root = dir.path() + "/Games";
    write_marker(dir.path() + "/Games/Zelda", "zelda64recomp", "1.2.2");
    ASSERT_TRUE(rl::files::make_dirs(dir.path() + "/Games/Not ours"));
    const std::vector<rl::Installed> found = rl::scan(places);
    ASSERT_EQ(found.size(), 1u);
    const rl::Installed *copy = rl::find_installed(found, "zelda64recomp");
    ASSERT_NE(copy, nullptr);
    EXPECT_EQ(copy->version, "1.2.2");
    EXPECT_EQ(copy->launch_options, "--x");
    EXPECT_EQ(copy->game_files, std::vector<std::string>{"rom.z64"});
}

TEST(RlInstall, SavingASettingKeepsTheInstallDate)
{
    TempDir dir;
    rl::Places places;
    places.games_root = dir.path() + "/Games";
    const std::string folder = dir.path() + "/Games/Zelda";
    ASSERT_TRUE(rl::files::make_dirs(folder));
    const std::string json = "{\"id\": \"zelda64recomp\", \"installed\": 1700000000}";
    ASSERT_TRUE(rl::files::write_atomic(folder + "/.recomplauncher.json", json));
    const rl::Installed before = rl::scan(places).at(0);
    std::string error;
    ASSERT_TRUE(rl::set_share_cpu(before, true, &error)) << error;
    const rl::Installed after = rl::scan(places).at(0);
    EXPECT_TRUE(after.share_cpu);
    EXPECT_EQ(after.installed_at, 1700000000);
}

TEST(RlInstall, PadPointerIsSavedWithTheGame)
{
    TempDir dir;
    rl::Places places;
    places.games_root = dir.path() + "/Games";
    write_marker(dir.path() + "/Games/Zelda", "zelda64recomp", "1.2.2");
    const rl::Installed before = rl::scan(places).at(0);
    EXPECT_FALSE(before.pad_pointer);
    std::string error;
    ASSERT_TRUE(rl::set_pad_pointer(before, true, &error)) << error;
    EXPECT_TRUE(rl::scan(places).at(0).pad_pointer);
}

TEST(RlInstall, CopiesAGameFileIntoItsFolder)
{
    TempDir dir;
    const std::string folder = dir.path() + "/Games/SoH";
    write_marker(folder, "shipwright", "9");
    ASSERT_TRUE(rl::files::write_atomic(dir.path() + "/oot.z64", "rom"));
    rl::Installed copy;
    copy.id = "shipwright";
    copy.folder = folder;
    rl::Game game;
    game.files_how = "folder";
    game.files_folder = ".";
    std::atomic<bool> cancel{false};
    std::string error;
    ASSERT_TRUE(rl::set_game_file(copy, game, dir.path() + "/oot.z64", {}, cancel, &error)) << error;
    EXPECT_TRUE(rl::files::is_file(folder + "/oot.z64"));
    rl::Places places;
    places.games_root = dir.path() + "/Games";
    const std::vector<rl::Installed> found = rl::scan(places);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].game_files.back(), "oot.z64");
    EXPECT_FALSE(rl::needs_game_file(found[0], game));
}

TEST(RlInstall, RecordsThePathOfACopyReadInPlace)
{
    TempDir dir;
    const std::string folder = dir.path() + "/Games/PGR4";
    write_marker(folder, "pgr4", "1");
    rl::Installed copy;
    copy.id = "pgr4";
    copy.folder = folder;
    rl::Game game;
    game.files_how = "flag";
    EXPECT_TRUE(rl::needs_game_file(copy, game));
    std::atomic<bool> cancel{false};
    std::string error;
    ASSERT_TRUE(rl::set_game_file(copy, game, "/mnt/usb0/pgr4.iso", {}, cancel, &error)) << error;
    rl::Places places;
    places.games_root = dir.path() + "/Games";
    const std::vector<rl::Installed> found = rl::scan(places);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].game_path, "/mnt/usb0/pgr4.iso");
    EXPECT_FALSE(rl::needs_game_file(found[0], game));
}

TEST(RlArt, FillCropsToTheTargetShape)
{
    rl::art::Image wide;
    wide.width = 4;
    wide.height = 2;
    wide.rgba.assign(4 * 2 * 4, 0);
    // The left and right columns red, the middle two green.
    for (int y = 0; y < 2; ++y)
    {
        for (int x = 0; x < 4; ++x)
        {
            const bool middle = x == 1 || x == 2;
            wide.rgba[static_cast<std::size_t>((y * 4 + x) * 4 + (middle ? 1 : 0))] = 255;
        }
    }
    const rl::art::Image square = rl::art::fill(wide, 2, 2);
    ASSERT_EQ(square.width, 2);
    // The middle is kept: every pixel is green.
    for (int i = 0; i < 4; ++i)
    {
        EXPECT_EQ(square.rgba[static_cast<std::size_t>(i * 4 + 1)], 255);
        EXPECT_EQ(square.rgba[static_cast<std::size_t>(i * 4)], 0);
    }
}

} // namespace
