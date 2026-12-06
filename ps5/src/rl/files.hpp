// RecompLauncher for PS5 - Files and folders, through plain POSIX calls.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The console's C library lacks the locale support iostreams and
// std::filesystem lean on, and openat/mkdirat take only AT_FDCWD there, so
// everything goes by absolute path with open/read/write/mkdir/opendir.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rl::files
{

bool exists(const std::string &path);
bool is_dir(const std::string &path);
bool is_file(const std::string &path);
std::int64_t size_of(const std::string &path); // -1 when it isn't a file

// mkdir -p. Folders are made 0777: FTP and other LAN tools on the console run
// as root, which has no permission bypass on /data (Playden learnt this).
bool make_dirs(const std::string &path);
// rm -rf; true when nothing is left.
bool remove_tree(const std::string &path);

struct Entry
{
    std::string name;
    bool dir = false;
};
// The names in a folder, without . and ..; empty when it can't be read.
std::vector<Entry> list(const std::string &path);
// The same, and why the folder couldn't be read (an errno), or 0 when it was.
std::vector<Entry> list(const std::string &path, int *error);

bool read_file(const std::string &path, std::string *out, std::int64_t limit = 64 << 20);
// Writes beside the target and renames over it, so a reader never sees half a file.
bool write_atomic(const std::string &path, std::string_view data);

// Copies one file. progress(done, total) returning false stops the copy.
using Progress = std::function<bool(std::int64_t done, std::int64_t total)>;
bool copy_file(const std::string &from, const std::string &to, const Progress &progress,
               std::string *error);

// Copies a folder and everything in it. progress counts bytes over the whole
// tree; returning false stops it.
bool copy_tree(const std::string &from, const std::string &to, const Progress &progress, std::string *error);

// Whether two existing paths are on the same drive (a rename between them works).
bool same_volume(const std::string &a, const std::string &b);

// Free bytes on the volume holding path; -1 when unknown.
std::int64_t free_space(const std::string &path);

std::string join(std::string_view folder, std::string_view name);
std::string parent(std::string_view path);
std::string base_name(std::string_view path);

// Every file under root, as paths relative to it with '/' between parts.
std::vector<std::string> walk(const std::string &root);

} // namespace rl::files
