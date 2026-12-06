// RecompLauncher for PS5 - Listing a folder, and why one can't be read.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/files.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <cerrno>
#include <string>

namespace
{

class TempDir
{
  public:
    TempDir()
    {
        char pattern[] = "/tmp/rl-files-XXXXXX";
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

} // namespace

TEST(RlFiles, AReadableFolderListsItsFiles)
{
    TempDir dir;
    ASSERT_TRUE(rl::files::write_atomic(dir.path() + "/game.nsp", "x"));
    int error = -1;
    const std::vector<rl::files::Entry> entries = rl::files::list(dir.path(), &error);
    EXPECT_EQ(error, 0);
    ASSERT_EQ(entries.size(), 1u);
    EXPECT_EQ(entries[0].name, "game.nsp");
}

TEST(RlFiles, AFolderThatCantBeOpenedSaysWhy)
{
    TempDir dir;
    int error = 0;
    const std::vector<rl::files::Entry> entries = rl::files::list(dir.path() + "/missing", &error);
    EXPECT_TRUE(entries.empty());
    EXPECT_EQ(error, ENOENT);
}
