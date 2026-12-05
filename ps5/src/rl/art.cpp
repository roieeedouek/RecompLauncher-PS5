// RecompLauncher for PS5 - Pictures: covers for the library and title art for Playden.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/art.hpp"

#include "rl/files.hpp"
#include "rl/sha256.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#define STBI_NO_STDIO
#define STBI_FAILURE_USERMSG
#include "third_party/stb/stb_image.h"
#define STBI_WRITE_NO_STDIO
#include "third_party/stb/stb_image_write.h"

namespace rl::art
{

namespace
{

// Pictures from the catalog are artwork, not posters: this keeps a broken or
// hostile file from asking for gigabytes.
constexpr int kMaxSide = 8192;

void append_bytes(void *context, void *data, int size)
{
    auto *out = static_cast<std::string *>(context);
    out->append(static_cast<const char *>(data), static_cast<std::size_t>(size));
}

} // namespace

bool decode(std::string_view bytes, Image *out, std::string *error)
{
    *out = Image();
    int width = 0;
    int height = 0;
    int channels = 0;
    const auto *data = reinterpret_cast<const stbi_uc *>(bytes.data());
    const int length = static_cast<int>(bytes.size());
    if (!stbi_info_from_memory(data, length, &width, &height, &channels))
    {
        *error = stbi_failure_reason() != nullptr ? stbi_failure_reason() : "not a picture";
        return false;
    }
    if (width > kMaxSide || height > kMaxSide)
    {
        *error = "picture too large";
        return false;
    }
    stbi_uc *pixels = stbi_load_from_memory(data, length, &width, &height, &channels, 4);
    if (pixels == nullptr)
    {
        *error = stbi_failure_reason() != nullptr ? stbi_failure_reason() : "damaged picture";
        return false;
    }
    out->width = width;
    out->height = height;
    out->rgba.assign(pixels, pixels + static_cast<std::size_t>(width) * height * 4);
    stbi_image_free(pixels);
    return true;
}

Image fill(const Image &image, int width, int height)
{
    Image out;
    if (image.empty() || width <= 0 || height <= 0)
        return out;
    out.width = width;
    out.height = height;
    out.rgba.resize(static_cast<std::size_t>(width) * height * 4);
    // The source rectangle with the target's shape, centred.
    const double scale = std::max(static_cast<double>(width) / image.width,
                                  static_cast<double>(height) / image.height);
    const double source_w = width / scale;
    const double source_h = height / scale;
    const double left = (image.width - source_w) / 2.0;
    const double top = (image.height - source_h) / 2.0;
    // A box filter over the source pixels each target pixel covers: smooth
    // when shrinking a 1920-wide hero to a cover, plain copies when growing.
    for (int y = 0; y < height; ++y)
    {
        const double y0 = top + y * source_h / height;
        const double y1 = top + (y + 1) * source_h / height;
        const int from_y = std::max(0, static_cast<int>(y0));
        const int to_y = std::min(image.height, std::max(from_y + 1, static_cast<int>(y1)));
        for (int x = 0; x < width; ++x)
        {
            const double x0 = left + x * source_w / width;
            const double x1 = left + (x + 1) * source_w / width;
            const int from_x = std::max(0, static_cast<int>(x0));
            const int to_x = std::min(image.width, std::max(from_x + 1, static_cast<int>(x1)));
            unsigned sum[4] = {0, 0, 0, 0};
            unsigned count = 0;
            for (int sy = from_y; sy < to_y; ++sy)
            {
                const std::uint8_t *row = image.rgba.data() + static_cast<std::size_t>(sy) * image.width * 4;
                for (int sx = from_x; sx < to_x; ++sx)
                {
                    for (int c = 0; c < 4; ++c)
                        sum[c] += row[sx * 4 + c];
                    ++count;
                }
            }
            std::uint8_t *pixel = out.rgba.data() + (static_cast<std::size_t>(y) * width + x) * 4;
            for (int c = 0; c < 4; ++c)
                pixel[c] = static_cast<std::uint8_t>(count == 0 ? 0 : sum[c] / count);
        }
    }
    return out;
}

bool write_png(const std::string &path, const Image &image, bool keep_alpha)
{
    if (image.empty())
        return false;
    std::string encoded;
    int good = 0;
    if (keep_alpha)
    {
        good = stbi_write_png_to_func(append_bytes, &encoded, image.width, image.height, 4,
                                      image.rgba.data(), image.width * 4);
    }
    else
    {
        // A background has no see-through parts: RGB is smaller.
        std::vector<std::uint8_t> rgb(static_cast<std::size_t>(image.width) * image.height * 3);
        for (std::size_t i = 0, n = rgb.size() / 3; i < n; ++i)
            std::memcpy(&rgb[i * 3], &image.rgba[i * 4], 3);
        good = stbi_write_png_to_func(append_bytes, &encoded, image.width, image.height, 3,
                                      rgb.data(), image.width * 3);
    }
    return good != 0 && files::write_atomic(path, encoded);
}

std::string cache_path(const std::string &folder, std::string_view url)
{
    return files::join(folder, sha256_hex(url).substr(0, 24) + ".img");
}

} // namespace rl::art
