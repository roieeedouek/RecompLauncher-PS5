// RecompLauncher for PS5 - A release's settings: its settings file, the choice shown, the command line.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/files.hpp"
#include "rl/game_settings.hpp"
#include "rl/install.hpp"
#include "rl/play.hpp"
#include "rl/settings_file.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <string>

namespace
{

class TempDir
{
  public:
    TempDir()
    {
        char pattern[] = "/tmp/rl-settings-XXXXXX";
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

// Earthworm Jim HD's settings, cut down: a file setting, one with "when",
// and one on the command line.
constexpr const char *kManifest = R"({
  "format": 1,
  "start": {"program": ["ewj.exe"], "args": ["--play"]},
  "config": [{"id": "main", "format": "toml",
              "file": [{"path": "{data}/games/ewj/ewj.toml"}]}],
  "settings": [
    {"id": "resolution", "label": "Resolution",
     "choices": [{"label": "720p", "set": {"resolution_scale": "1"}},
                 {"label": "1440p", "set": {"resolution_scale": "2"}}],
     "defaults": {"resolution_scale": "1"}},
    {"id": "size", "label": "Window size", "when": {"fullscreen": "false"},
     "choices": [{"label": "Small", "set": {"window_scale": "1"}}],
     "defaults": {"fullscreen": "true"}},
    {"id": "renderer", "label": "Renderer", "in": "args",
     "choices": [{"label": "Game's option", "args": []},
                 {"label": "Vulkan", "args": ["--gpu", "vulkan"]}]},
    {"id": "sens", "label": "Sensitivity", "slider": {"key": "sens", "min": 1, "max": 5}}
  ]
})";

rl::Installed release_in(const TempDir &dir)
{
    const std::string folder = dir.path() + "/Games/EWJ";
    EXPECT_TRUE(rl::files::make_dirs(folder));
    std::string pe(0x48, '\0');
    pe[0] = 'M';
    pe[1] = 'Z';
    pe[0x3c] = 0x40;
    pe[0x40] = 'P';
    pe[0x41] = 'E';
    pe[0x44] = static_cast<char>(0x64);
    pe[0x45] = static_cast<char>(0x86);
    EXPECT_TRUE(rl::files::write_atomic(folder + "/ewj.exe", pe));
    EXPECT_TRUE(rl::files::write_atomic(folder + "/recomplauncher.json", kManifest));
    rl::Installed copy;
    copy.id = "ewj";
    copy.name = "EWJ";
    copy.folder = folder;
    copy.program = "ewj.exe";
    return copy;
}

std::string settings_text(const rl::Installed &copy)
{
    std::string text;
    rl::files::read_file(copy.folder + "/recompdata/games/ewj/ewj.toml", &text);
    return text;
}

} // namespace

TEST(RlSettingsFile, ATomlValueKeepsItsQuotes)
{
    const rl::SettingsFile file = rl::SettingsFile::from_text("gpu = \"vulkan\" # the driver\n", "toml");
    std::string value;
    ASSERT_TRUE(file.get("gpu", &value));
    EXPECT_EQ(value, "\"vulkan\"");
}

TEST(RlSettingsFile, SettingAValueKeepsTheLinesComment)
{
    rl::SettingsFile file = rl::SettingsFile::from_text("scale = 1  # 1 is 720p\n", "toml");
    file.set("scale", "2");
    EXPECT_EQ(file.text(), "scale = 2  # 1 is 720p\n");
}

TEST(RlSettingsFile, ANewTopLevelTomlKeyGoesBeforeTheFirstTable)
{
    rl::SettingsFile file = rl::SettingsFile::from_text("a = 1\n\n[gpu]\nb = 2\n", "toml");
    file.set("c", "3");
    EXPECT_EQ(file.text(), "a = 1\nc = 3\n\n[gpu]\nb = 2\n");
}

TEST(RlSettingsFile, AKeyWithASectionIsLookedForInIt)
{
    const rl::SettingsFile file = rl::SettingsFile::from_text("[Audio]\nVolume=3\n[Video]\nVolume=7\n", "ini");
    std::string value;
    ASSERT_TRUE(file.get("video/Volume", &value));
    EXPECT_EQ(value, "7");
}

TEST(RlSettingsFile, AMissingSectionIsAddedAtTheEnd)
{
    rl::SettingsFile file = rl::SettingsFile::from_text("a=1\n", "ini");
    file.set("Video/Fullscreen", "1");
    EXPECT_EQ(file.text(), "a=1\n\n[Video]\nFullscreen=1\n");
}

TEST(RlSettingsFile, ACommentedOutKeyIsSwitchedOn)
{
    rl::SettingsFile file = rl::SettingsFile::from_text("; VH_SCALE=1\n", "ini");
    file.set("VH_SCALE", "2");
    EXPECT_EQ(file.text(), "VH_SCALE=2\n");
}

TEST(RlSettingsFile, ANewKeyCopiesTheFilesEqualsStyle)
{
    rl::SettingsFile file = rl::SettingsFile::from_text("a=1\n", "toml");
    file.set("b", "2");
    EXPECT_EQ(file.text(), "a=1\nb=2\n");
}

TEST(RlSettingsFile, ValuesCompareAsTheGameMeansThem)
{
    EXPECT_TRUE(rl::same_setting_value("1.0", "1"));
    EXPECT_TRUE(rl::same_setting_value("\"Vulkan\"", "vulkan"));
    EXPECT_FALSE(rl::same_setting_value("2", "1"));
}

TEST(RlSettings, TheManifestListsSettingsWithChoicesOnly)
{
    rl::Manifest manifest;
    std::string error;
    ASSERT_TRUE(rl::parse_manifest(kManifest, &manifest, &error)) << error;
    ASSERT_EQ(manifest.settings.size(), 3u);
    EXPECT_EQ(manifest.settings[2].target, "args");
    ASSERT_EQ(manifest.config.size(), 1u);
    EXPECT_EQ(manifest.config[0].format, "toml");
}

TEST(RlSettings, AMissingKeyShowsTheGamesDefault)
{
    TempDir dir;
    const rl::Installed copy = release_in(dir);
    rl::Manifest manifest;
    const std::vector<rl::SettingState> states = rl::game_settings(copy, &manifest);
    ASSERT_EQ(states.size(), 3u);
    EXPECT_EQ(states[0].choice, 0);
    EXPECT_TRUE(states[0].editable);
}

TEST(RlSettings, AChoiceIsWrittenIntoTheGamesFile)
{
    TempDir dir;
    const rl::Installed copy = release_in(dir);
    std::string message;
    ASSERT_TRUE(rl::choose_setting(copy, "resolution", 1, &message)) << message;
    EXPECT_EQ(settings_text(copy), "resolution_scale = 2\n");
    rl::Manifest manifest;
    EXPECT_EQ(rl::game_settings(copy, &manifest)[0].choice, 1);
}

TEST(RlSettings, ASettingIsGreyedOutUntilItsWhenMatches)
{
    TempDir dir;
    const rl::Installed copy = release_in(dir);
    rl::Manifest manifest;
    EXPECT_FALSE(rl::game_settings(copy, &manifest)[1].applies);
    ASSERT_TRUE(rl::files::make_dirs(copy.folder + "/recompdata/games/ewj"));
    ASSERT_TRUE(rl::files::write_atomic(copy.folder + "/recompdata/games/ewj/ewj.toml", "fullscreen = false\n"));
    EXPECT_TRUE(rl::game_settings(copy, &manifest)[1].applies);
}

TEST(RlSettings, ACommandLineChoiceIsRememberedWithTheGame)
{
    TempDir dir;
    const rl::Installed copy = release_in(dir);
    std::string message;
    ASSERT_TRUE(rl::choose_setting(copy, "renderer", 1, &message)) << message;
    std::string marker;
    ASSERT_TRUE(rl::files::read_file(copy.folder + "/.recomplauncher.json", &marker));
    EXPECT_NE(marker.find("\"picks\": {\"renderer\": 1}"), std::string::npos);
}

TEST(RlSettings, ACommandLineChoiceIsAddedOnPlay)
{
    TempDir dir;
    rl::Installed copy = release_in(dir);
    copy.picks["renderer"] = 1;
    rl::PlayPlan plan;
    std::string error;
    ASSERT_TRUE(rl::make_plan(copy, rl::Game(), rl::PlayStep::play, &plan, &error)) << error;
    EXPECT_EQ(plan.profile.arguments, "--play --gpu vulkan");
}
