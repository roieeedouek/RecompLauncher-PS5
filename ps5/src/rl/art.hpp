// RecompLauncher for PS5 - Pictures: covers for the library and title art for Playden.
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rl::art
{

struct Image
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba; // top row first

    bool empty() const
    {
        return width <= 0 || height <= 0;
    }
};

// PNG, JPEG and the other formats stb_image reads.
bool decode(std::string_view bytes, Image *out, std::string *error);

// Scales the picture to fill width x height, cutting what doesn't fit and
// keeping the middle (what Playden does with a background).
Image fill(const Image &image, int width, int height);

// Writes an 8-bit RGB(A) PNG; Playden reads only PNG for title art.
bool write_png(const std::string &path, const Image &image, bool keep_alpha);

// The file a picture from url is cached in under folder.
std::string cache_path(const std::string &folder, std::string_view url);

} // namespace rl::art
