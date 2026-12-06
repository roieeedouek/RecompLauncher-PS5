// RecompLauncher for PS5 - prospero-win profile and path tests.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/files.hpp"
#include "rl/wine.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <string>

namespace
{

rl::wine::Profile zelda()
{
    rl::wine::Profile profile;
    profile.id = "zelda64recomp";
    profile.name = "Zelda 64 Recompiled";
    profile.executable = rl::wine::windows_path("Zelda 64 Recompiled", "Zelda64Recompiled.exe");
    profile.working_directory = rl::wine::windows_path("Zelda 64 Recompiled", "");
    return profile;
}

std::string write_temp(const std::string &bytes)
{
    char pattern[] = "/tmp/rl-pe-XXXXXX";
    const int fd = ::mkstemp(pattern);
    EXPECT_GE(fd, 0);
    EXPECT_EQ(::write(fd, bytes.data(), bytes.size()), static_cast<ssize_t>(bytes.size()));
    ::close(fd);
    return pattern;
}

std::string pe_with_machine(unsigned machine)
{
    std::string bytes(0x48, '\0');
    bytes[0] = 'M';
    bytes[1] = 'Z';
    bytes[0x3c] = 0x40;
    bytes[0x40] = 'P';
    bytes[0x41] = 'E';
    bytes[0x44] = static_cast<char>(machine & 0xff);
    bytes[0x45] = static_cast<char>(machine >> 8);
    return bytes;
}

TEST(RlWine, WindowsPathsUseBackslashes)
{
    EXPECT_EQ(rl::wine::windows_path("Ship of Harkinian", "bin/soh.exe"), "C:\\Games\\Ship of Harkinian\\bin\\soh.exe");
    EXPECT_EQ(rl::wine::windows_path("Game", ""), "C:\\Games\\Game");
}

TEST(RlWine, LayoutKeepsGamesInTheSharedPrefix)
{
    rl::wine::Layout layout;
    EXPECT_EQ(layout.games(), "/data/recomplauncher/wine/prefixes/recomps/drive_c/Games");
    EXPECT_EQ(layout.profile_path("soh"), "/data/recomplauncher/wine/profiles/soh.profile");
}

TEST(RlWine, ProfileIdsAreRunnerSafe)
{
    EXPECT_EQ(rl::wine::profile_id("Zelda64Recomp"), "zelda64recomp");
    EXPECT_EQ(rl::wine::profile_id("fs2open.github.com"), "fs2open-github-com");
    EXPECT_EQ(rl::wine::profile_id(""), "game");
}

TEST(RlWine, ReadsTheArchitectureFromThePeHeader)
{
    const std::string pe64 = write_temp(pe_with_machine(0x8664));
    const std::string pe32 = write_temp(pe_with_machine(0x014c));
    const std::string text = write_temp("not a program");
    EXPECT_EQ(rl::wine::architecture_of(pe64), rl::wine::Architecture::pe64);
    EXPECT_EQ(rl::wine::architecture_of(pe32), rl::wine::Architecture::pe32);
    EXPECT_EQ(rl::wine::architecture_of(text), rl::wine::Architecture::unknown);
    for (const std::string &path : {pe64, pe32, text})
        ::unlink(path.c_str());
}

TEST(RlWine, ProfileHasTheApplicationTheRunnerNeeds)
{
    std::string error;
    const std::string text = rl::wine::profile_text(zelda(), &error);
    ASSERT_FALSE(text.empty()) << error;
    EXPECT_NE(text.find("[application]\nid = zelda64recomp\n"), std::string::npos);
    EXPECT_NE(text.find("executable = C:\\Games\\Zelda 64 Recompiled\\Zelda64Recompiled.exe\n"), std::string::npos);
    EXPECT_NE(text.find("prefix = recomps\nruntime = wine-wow64\narchitecture = pe64\n"), std::string::npos);
    EXPECT_NE(text.find("mode = xinput\n"), std::string::npos);
    EXPECT_EQ(text.find("[debug]"), std::string::npos);
}

TEST(RlWine, ThreadSchedulingIsARuntimeRow)
{
    rl::wine::Profile profile = zelda();
    profile.thread_scheduling = true;
    std::string error;
    const std::string text = rl::wine::profile_text(profile, &error);
    EXPECT_NE(text.find("\n[runtime]\nthread_scheduling = true\n"), std::string::npos);
}

TEST(RlWine, PadPointerMovesThePointerAndKeepsTheController)
{
    rl::wine::Profile profile = zelda();
    profile.pad_pointer = true;
    std::string error;
    const std::string text = rl::wine::profile_text(profile, &error);
    EXPECT_NE(text.find("[input]\nmode = xinput\nmouse = right_stick\ntouchpad = mouse_left\n"), std::string::npos);
}

TEST(RlWine, NoPointerRowsWithoutPadPointer)
{
    std::string error;
    const std::string text = rl::wine::profile_text(zelda(), &error);
    EXPECT_EQ(text.find("mouse ="), std::string::npos);
}

TEST(RlWine, ProfileRefusesALineBreak)
{
    rl::wine::Profile profile = zelda();
    profile.arguments = "--a\n[application]";
    std::string error;
    EXPECT_TRUE(rl::wine::profile_text(profile, &error).empty());
    EXPECT_NE(error.find("line break"), std::string::npos);
}

TEST(RlWine, ProfilePassesOnlyTheRunnersVariables)
{
    rl::wine::Profile profile = zelda();
    profile.env = {{"DXVK_HUD", "fps"}};
    std::string error;
    const std::string text = rl::wine::profile_text(profile, &error);
    EXPECT_NE(text.find("[debug]\nenv = DXVK_HUD=fps\n"), std::string::npos);
    profile.env = {{"RECOMPLAUNCHER", "1"}};
    EXPECT_TRUE(rl::wine::profile_text(profile, &error).empty());
    EXPECT_FALSE(rl::wine::allowed_env_name("PATH"));
    EXPECT_TRUE(rl::wine::allowed_env_name("RADV_PERFTEST"));
}

TEST(RlWine, HudVariablesAreTheRunnersWhileItCountsFrames)
{
    rl::wine::Profile profile = zelda();
    profile.show_fps = true;
    profile.env = {{"DXVK_HUD", "fps"}};
    std::string error;
    EXPECT_TRUE(rl::wine::profile_text(profile, &error).empty());
    EXPECT_NE(error.find("frame counter"), std::string::npos);
}

TEST(RlWine, ProfileRefusesAnUnknownArchitecture)
{
    rl::wine::Profile profile = zelda();
    profile.architecture = rl::wine::Architecture::unknown;
    std::string error;
    EXPECT_TRUE(rl::wine::profile_text(profile, &error).empty());
}

} // namespace
