// RecompLauncher for PS5 - A game's own settings file, edited line by line.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The settings a release lists in recomplauncher.json (docs/DEVELOPERS.md,
// "Settings: in the launcher") are keys in the game's TOML or INI file. The
// file is edited a line at a time, the way the desktop launcher does it
// (src-tauri/src/profile.rs, File), so the game's comments, order and the
// keys the launcher doesn't know stay as they are.

#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace rl
{

class SettingsFile
{
  public:
    // format is "toml" or "ini". A file that isn't there reads as empty.
    static SettingsFile open(const std::string &path, std::string_view format);
    static SettingsFile from_text(std::string_view text, std::string_view format);

    bool existed() const
    {
        return existed_;
    }
    // A key's value as written (TOML strings keep their quotes). A key may
    // name its section: "Graphics/Fullscreen". A plain key is looked for
    // anywhere in the file.
    bool get(std::string_view key, std::string *value) const;
    void set(std::string_view key, std::string_view value);
    std::string text() const;
    bool save(std::string *error) const;

  private:
    struct Range
    {
        std::size_t begin = 0;
        std::size_t end = 0;
    };
    bool range(std::string_view section, Range *out) const;
    std::string_view equals_style() const;

    std::string path_;
    std::string format_;
    std::vector<std::string> lines_;
    bool existed_ = false;
};

// Two values as the same setting: quotes aside, numbers by value, words in
// any case ("1.0" is "1", "True" is "true").
bool same_setting_value(std::string_view a, std::string_view b);

} // namespace rl
