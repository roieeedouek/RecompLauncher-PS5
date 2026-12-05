// RecompLauncher for PS5 - Unpacking a recomp's .zip.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Stored and deflated entries, Zip64 sizes and offsets, and a CRC check on
// every file. Names written with Windows backslashes are read as folders. A
// name that would land outside the target (an absolute path, a drive letter
// or a ".." part) refuses the whole archive.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rl::zip
{

struct Entry
{
    std::string name; // '/' between parts, never starting with one
    std::uint64_t local_offset = 0;
    std::uint64_t packed = 0;
    std::uint64_t size = 0;
    std::uint32_t crc = 0;
    std::uint16_t method = 0;
    bool dir = false;
};

// Reads the central directory of the archive at path.
bool read_entries(const std::string &path, std::vector<Entry> *out, std::string *error);

// The folder every entry sits in when there is exactly one ("Game-v1/"), so
// the game lands in the target and not one level down; empty otherwise.
std::string single_top_folder(const std::vector<Entry> &entries);

// Whether a name is safe to write under a target folder.
bool safe_name(std::string_view name);

// Unpacks the archive into target (made if needed), leaving strip off the
// front of each name. progress(done, total) counts unpacked bytes; returning
// false stops it.
using Progress = std::function<bool(std::uint64_t done, std::uint64_t total)>;
bool extract(const std::string &path, const std::string &target, const std::string &strip,
             const Progress &progress, std::string *error);

} // namespace rl::zip
