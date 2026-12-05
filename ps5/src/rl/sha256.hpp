// RecompLauncher for PS5 - SHA-256, to check a download against GitHub's digest.
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace rl
{

class Sha256
{
  public:
    Sha256();
    void add(const void *data, std::size_t size);
    // Lower-case hex. The object can't take more data afterwards.
    std::string hex();

  private:
    void block(const std::uint8_t *data);

    std::uint32_t state_[8];
    std::uint8_t buffer_[64];
    std::size_t buffered_ = 0;
    std::uint64_t length_ = 0;
};

std::string sha256_hex(std::string_view data);
// The digest of a file, or empty when it can't be read.
std::string sha256_file(const std::string &path);

} // namespace rl
