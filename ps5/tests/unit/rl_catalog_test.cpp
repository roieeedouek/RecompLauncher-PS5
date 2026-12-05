// RecompLauncher for PS5 - Catalog tests.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/catalog.hpp"

#include <gtest/gtest.h>

namespace
{

constexpr const char *kCatalog = R"({
  "catalogVersion": 1,
  "updated": "2026-12-05",
  "origins": [{"id": "n64", "name": "Nintendo 64"}],
  "apps": [
    {"id": "zelda64recomp", "name": "Zelda 64: Recompiled", "origin": "n64", "repo": "Zelda64Recomp/Zelda64Recomp",
     "tag": "v1.2.2", "downloads": 10, "assets": {"windows": "Zelda64Recompiled-*-Windows.zip"},
     "boot": {"kind": "portable", "start": "Zelda64Recompiled.exe", "files": {"how": "self", "what": "Your ROM"}}},
    {"id": "popular", "name": "Popular", "downloads": 99, "assets": {"windows": "Popular-win64.zip"}},
    {"id": "installer", "name": "Installer", "assets": {"windows": "Setup-*.exe"}},
    {"id": "zip-installer", "name": "Zip installer", "assets": {"windows": "x.zip"}, "boot": {"kind": "installer"}},
    {"id": "soon", "name": "Soon", "soon": true, "assets": {"windows": "Soon.zip"}},
    {"id": "linux-only", "name": "Linux only", "assets": {"linux": "x.AppImage"}}
  ]
})";

TEST(RlCatalog, KeepsWindowsZipsMostDownloadedFirst)
{
    rl::Catalog catalog;
    std::string error;
    ASSERT_TRUE(rl::parse_catalog(kCatalog, &catalog, &error)) << error;
    ASSERT_EQ(catalog.games.size(), 2u);
    EXPECT_EQ(catalog.games[0].id, "popular");
    EXPECT_EQ(catalog.games[1].id, "zelda64recomp");
    EXPECT_EQ(catalog.listed, 6u);
    EXPECT_EQ(catalog.updated, "2026-12-05");
}

TEST(RlCatalog, ReadsBootDetails)
{
    rl::Catalog catalog;
    std::string error;
    ASSERT_TRUE(rl::parse_catalog(kCatalog, &catalog, &error));
    const rl::Game *zelda = catalog.find("zelda64recomp");
    ASSERT_NE(zelda, nullptr);
    EXPECT_EQ(zelda->start, "Zelda64Recompiled.exe");
    EXPECT_EQ(zelda->files_how, "self");
    EXPECT_EQ(zelda->files_what, "Your ROM");
    EXPECT_EQ(catalog.origin_name("n64"), "Nintendo 64");
    EXPECT_EQ(catalog.origin_name("ps9"), "ps9");
}

TEST(RlCatalog, WildcardsMatchTheDesktopRule)
{
    EXPECT_TRUE(rl::wild("Zelda64Recompiled-*-Windows.zip", "Zelda64Recompiled-v1.2.2-Windows.zip"));
    EXPECT_TRUE(rl::wild("ssbu-*053.zip", "SSBU-runtime-daa0053.zip"));
    EXPECT_FALSE(rl::wild("Foo-*.zip", "Foo-1.7z"));
    EXPECT_TRUE(rl::wild("*", "anything"));
    EXPECT_TRUE(rl::wild("a?c", "abc"));
}

constexpr const char *kReleases = R"([
  {"tag_name": "v2.0-beta", "prerelease": true, "assets": [{"name": "Zelda64Recompiled-v2.0-Windows.zip", "browser_download_url": "https://x/beta.zip"}]},
  {"tag_name": "v1.2.2", "assets": [
    {"name": "Zelda64Recompiled-v1.2.2-Linux-X64.zip", "browser_download_url": "https://x/linux.zip"},
    {"name": "Zelda64Recompiled-v1.2.2-Windows.zip", "size": 28940501,
     "browser_download_url": "https://x/win.zip", "digest": "sha256:D02B95F1"}
  ]}
])";

TEST(RlCatalog, PicksTheCatalogsReleaseAndPattern)
{
    rl::Game game;
    game.tag = "v1.2.2";
    game.asset_pattern = "Zelda64Recompiled-*-Windows.zip";
    rl::ReleaseFile file;
    std::string error;
    ASSERT_TRUE(rl::pick_release_file(kReleases, game, &file, &error)) << error;
    EXPECT_EQ(file.tag, "v1.2.2");
    EXPECT_EQ(file.url, "https://x/win.zip");
    EXPECT_EQ(file.size, 28940501);
    EXPECT_EQ(file.sha256, "d02b95f1");
}

TEST(RlCatalog, SkipsPreReleasesWithoutACatalogTag)
{
    rl::Game game;
    game.asset_pattern = "Zelda64Recompiled-*-Windows.zip";
    rl::ReleaseFile file;
    std::string error;
    ASSERT_TRUE(rl::pick_release_file(kReleases, game, &file, &error)) << error;
    EXPECT_EQ(file.tag, "v1.2.2");
}

TEST(RlCatalog, FallsBackToAWindowsZipWhenThePatternMisses)
{
    rl::Game game;
    game.asset_pattern = "Renamed-*.zip";
    rl::ReleaseFile file;
    std::string error;
    ASSERT_TRUE(rl::pick_release_file(kReleases, game, &file, &error)) << error;
    EXPECT_EQ(file.name, "Zelda64Recompiled-v1.2.2-Windows.zip");
}

TEST(RlCatalog, PassesOnGitHubsError)
{
    rl::Game game;
    rl::ReleaseFile file;
    std::string error;
    EXPECT_FALSE(rl::pick_release_file(R"({"message": "API rate limit exceeded"})", game, &file, &error));
    EXPECT_EQ(error, "API rate limit exceeded");
}

TEST(RlCatalog, WindowsZipGuessLeavesArmOut)
{
    EXPECT_TRUE(rl::looks_like_windows_zip("Game-Win64.zip"));
    EXPECT_FALSE(rl::looks_like_windows_zip("Game-Windows-ARM64.zip"));
    EXPECT_FALSE(rl::looks_like_windows_zip("Game-Linux.zip"));
    EXPECT_FALSE(rl::looks_like_windows_zip("Game-Windows.7z"));
}

} // namespace
