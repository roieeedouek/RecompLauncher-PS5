// RecompLauncher for PS5 - Zip, SHA-256 and file helper tests.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/files.hpp"
#include "rl/sha256.hpp"
#include "rl/zip.hpp"

#include <gtest/gtest.h>
#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

namespace
{

struct ZipFile
{
    std::string name;
    std::string data;
    bool deflate = true;
};

void put16(std::string *out, unsigned value)
{
    out->push_back(static_cast<char>(value & 0xFF));
    out->push_back(static_cast<char>((value >> 8) & 0xFF));
}

void put32(std::string *out, unsigned long value)
{
    put16(out, static_cast<unsigned>(value & 0xFFFF));
    put16(out, static_cast<unsigned>((value >> 16) & 0xFFFF));
}

std::string raw_deflate(const std::string &data)
{
    z_stream stream{};
    deflateInit2(&stream, 9, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    std::string out(deflateBound(&stream, static_cast<uLong>(data.size())) + 16, '\0');
    stream.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.data()));
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = reinterpret_cast<Bytef *>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    deflate(&stream, Z_FINISH);
    out.resize(stream.total_out);
    deflateEnd(&stream);
    return out;
}

// A small but real zip archive, built the way the format describes it.
std::string make_zip(const std::vector<ZipFile> &list)
{
    std::string body;
    std::string directory;
    for (const ZipFile &file : list)
    {
        const std::string packed = file.deflate ? raw_deflate(file.data) : file.data;
        const unsigned long crc =
            crc32(0L, reinterpret_cast<const Bytef *>(file.data.data()), static_cast<uInt>(file.data.size()));
        const unsigned method = file.deflate ? 8 : 0;
        const unsigned long offset = body.size();
        put32(&body, 0x04034b50);
        put16(&body, 20);
        put16(&body, 0);
        put16(&body, method);
        put32(&body, 0);
        put32(&body, crc);
        put32(&body, packed.size());
        put32(&body, file.data.size());
        put16(&body, static_cast<unsigned>(file.name.size()));
        put16(&body, 0);
        body += file.name;
        body += packed;
        put32(&directory, 0x02014b50);
        put16(&directory, 20);
        put16(&directory, 20);
        put16(&directory, 0);
        put16(&directory, method);
        put32(&directory, 0);
        put32(&directory, crc);
        put32(&directory, packed.size());
        put32(&directory, file.data.size());
        put16(&directory, static_cast<unsigned>(file.name.size()));
        put16(&directory, 0);
        put16(&directory, 0);
        put16(&directory, 0);
        put16(&directory, 0);
        put32(&directory, 0);
        put32(&directory, offset);
        directory += file.name;
    }
    std::string out = body + directory;
    put32(&out, 0x06054b50);
    put16(&out, 0);
    put16(&out, 0);
    put16(&out, static_cast<unsigned>(list.size()));
    put16(&out, static_cast<unsigned>(list.size()));
    put32(&out, directory.size());
    put32(&out, body.size());
    put16(&out, 0);
    return out;
}

class TempDir
{
  public:
    TempDir()
    {
        char pattern[] = "/tmp/rl-test-XXXXXX";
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

std::string write_zip(const TempDir &dir, const std::vector<ZipFile> &list)
{
    const std::string path = dir.path() + "/game.zip";
    EXPECT_TRUE(rl::files::write_atomic(path, make_zip(list)));
    return path;
}

TEST(RlSha256, MatchesKnownDigests)
{
    EXPECT_EQ(rl::sha256_hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(rl::sha256_hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const std::string million(1000000, 'a');
    EXPECT_EQ(rl::sha256_hex(million), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(RlZip, ExtractsStoredAndDeflatedFiles)
{
    TempDir dir;
    const std::string big(300000, 'x');
    const std::string zip = write_zip(dir, {{"Game.exe", "MZ program", false}, {"data/big.bin", big, true}});
    const std::string target = dir.path() + "/out";
    std::string error;
    ASSERT_TRUE(rl::zip::extract(zip, target, "", nullptr, &error)) << error;
    std::string read;
    ASSERT_TRUE(rl::files::read_file(target + "/Game.exe", &read));
    EXPECT_EQ(read, "MZ program");
    ASSERT_TRUE(rl::files::read_file(target + "/data/big.bin", &read));
    EXPECT_EQ(read, big);
}

TEST(RlZip, StripsASingleTopFolder)
{
    TempDir dir;
    const std::string zip = write_zip(dir, {{"Game-v1/", "", false}, {"Game-v1/Game.exe", "MZ", true}});
    std::vector<rl::zip::Entry> entries;
    std::string error;
    ASSERT_TRUE(rl::zip::read_entries(zip, &entries, &error)) << error;
    const std::string top = rl::zip::single_top_folder(entries);
    EXPECT_EQ(top, "Game-v1");
    ASSERT_TRUE(rl::zip::extract(zip, dir.path() + "/out", top, nullptr, &error)) << error;
    EXPECT_TRUE(rl::files::is_file(dir.path() + "/out/Game.exe"));
}

TEST(RlZip, KeepsTwoTopFolders)
{
    TempDir dir;
    const std::string zip = write_zip(dir, {{"a/x.exe", "1", true}, {"b/y.dll", "2", true}});
    std::vector<rl::zip::Entry> entries;
    std::string error;
    ASSERT_TRUE(rl::zip::read_entries(zip, &entries, &error));
    EXPECT_EQ(rl::zip::single_top_folder(entries), "");
}

TEST(RlZip, ReadsWindowsBackslashesAsFolders)
{
    TempDir dir;
    const std::string zip = write_zip(dir, {{"bin\\Game.exe", "MZ", true}});
    std::string error;
    ASSERT_TRUE(rl::zip::extract(zip, dir.path() + "/out", "", nullptr, &error)) << error;
    EXPECT_TRUE(rl::files::is_file(dir.path() + "/out/bin/Game.exe"));
}

TEST(RlZip, RefusesNamesOutsideTheTarget)
{
    TempDir dir;
    const std::string zip = write_zip(dir, {{"../evil.exe", "MZ", true}});
    std::string error;
    EXPECT_FALSE(rl::zip::extract(zip, dir.path() + "/out", "", nullptr, &error));
    EXPECT_FALSE(rl::files::exists(dir.path() + "/evil.exe"));
    EXPECT_FALSE(rl::zip::safe_name("/etc/passwd"));
    EXPECT_FALSE(rl::zip::safe_name("C:/Windows"));
    EXPECT_TRUE(rl::zip::safe_name("a/..b/c"));
}

TEST(RlZip, NoticesADamagedFile)
{
    TempDir dir;
    std::string archive = make_zip({{"Game.exe", "MZ program", false}});
    archive[30 + 8] = 'X'; // a byte of the stored data, so the CRC no longer fits
    const std::string zip = dir.path() + "/game.zip";
    ASSERT_TRUE(rl::files::write_atomic(zip, archive));
    std::string error;
    EXPECT_FALSE(rl::zip::extract(zip, dir.path() + "/out", "", nullptr, &error));
    EXPECT_NE(error.find("checksum"), std::string::npos);
}

TEST(RlZip, RefusesSomethingElse)
{
    TempDir dir;
    const std::string path = dir.path() + "/not.zip";
    ASSERT_TRUE(rl::files::write_atomic(path, "<html>rate limited</html>"));
    std::vector<rl::zip::Entry> entries;
    std::string error;
    EXPECT_FALSE(rl::zip::read_entries(path, &entries, &error));
}

TEST(RlFiles, WalkListsNestedFiles)
{
    TempDir dir;
    ASSERT_TRUE(rl::files::make_dirs(dir.path() + "/a/b"));
    ASSERT_TRUE(rl::files::write_atomic(dir.path() + "/a/b/c.txt", "x"));
    ASSERT_TRUE(rl::files::write_atomic(dir.path() + "/top.txt", "y"));
    std::vector<std::string> found = rl::files::walk(dir.path());
    std::sort(found.begin(), found.end());
    EXPECT_EQ(found, (std::vector<std::string>{"a/b/c.txt", "top.txt"}));
}

} // namespace
