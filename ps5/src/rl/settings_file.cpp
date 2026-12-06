// RecompLauncher for PS5 - A game's own settings file, edited line by line.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/settings_file.hpp"

#include "rl/files.hpp"

#include <cctype>
#include <cmath>
#include <cstdlib>

namespace rl
{

namespace
{

bool is_space(char c)
{
    return std::isspace(static_cast<unsigned char>(c)) != 0;
}

std::string_view trim(std::string_view text)
{
    while (!text.empty() && is_space(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && is_space(text.back()))
        text.remove_suffix(1);
    return text;
}

std::size_t skip_spaces(std::string_view line, std::size_t at)
{
    while (at < line.size() && is_space(line[at]))
        ++at;
    return at;
}

bool equal_ignoring_case(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

// "[Graphics]" names a section; "[[...]]" (a TOML array of tables) doesn't.
bool header_of(std::string_view line, std::string_view *name)
{
    const std::string_view text = trim(line);
    if (text.size() < 2 || text[0] != '[' || text[1] == '[')
        return false;
    const std::size_t close = text.find(']');
    if (close == std::string_view::npos)
        return false;
    *name = trim(text.substr(1, close - 1));
    return true;
}

// Where a key's value is on its line: `name = value  # comment`. TOML values
// end at a space or a comment outside quotes, INI values at ; or #.
struct KeyLine
{
    std::size_t value_begin = 0;
    std::size_t value_end = 0;
};

bool match_key_line(std::string_view line, std::string_view name, bool ini, KeyLine *out)
{
    std::size_t at = skip_spaces(line, 0);
    if (line.compare(at, name.size(), name) != 0)
        return false;
    at = skip_spaces(line, at + name.size());
    if (at >= line.size() || line[at] != '=')
        return false;
    at = skip_spaces(line, at + 1);
    out->value_begin = at;
    if (ini)
    {
        std::size_t end = line.find_first_of(";#", at);
        if (end == std::string_view::npos)
            end = line.size();
        while (end > at && is_space(line[end - 1]))
            --end;
        out->value_end = end;
        return true;
    }
    while (at < line.size() && line[at] != '#' && !is_space(line[at]))
    {
        const std::size_t close = line[at] == '"' ? line.find('"', at + 1) : std::string_view::npos;
        at = close == std::string_view::npos ? at + 1 : close + 1;
    }
    out->value_end = at;
    return true;
}

// `;name=2` or `# name = true`: the key written out but switched off. Gives
// the length of the line up to its value.
bool match_commented_line(std::string_view line, std::string_view name, std::size_t *key_at, std::size_t *value_at)
{
    std::size_t at = skip_spaces(line, 0);
    if (at >= line.size() || (line[at] != ';' && line[at] != '#'))
        return false;
    while (at < line.size() && (line[at] == ';' || line[at] == '#'))
        ++at;
    at = skip_spaces(line, at);
    KeyLine key;
    if (!match_key_line(line.substr(at), name, false, &key))
        return false;
    *key_at = at;
    *value_at = at + key.value_begin;
    return true;
}

// "Graphics/Fullscreen" is Fullscreen under [Graphics].
void split_key(std::string_view key, std::string_view *section, std::string_view *name)
{
    *section = {};
    *name = key;
    const std::size_t slash = key.find('/');
    if (slash == std::string_view::npos)
        return;
    const std::string_view before = trim(key.substr(0, slash));
    const std::string_view after = trim(key.substr(slash + 1));
    if (before.empty() || after.empty())
        return;
    *section = before;
    *name = after;
}

bool parse_number(std::string_view text, double *out)
{
    if (text.empty())
        return false;
    const std::string copy(text);
    char *end = nullptr;
    *out = std::strtod(copy.c_str(), &end);
    return end == copy.c_str() + copy.size();
}

std::string_view unquoted(std::string_view text)
{
    text = trim(text);
    while (!text.empty() && (text.front() == '"' || text.front() == '\''))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == '"' || text.back() == '\''))
        text.remove_suffix(1);
    return trim(text);
}

} // namespace

SettingsFile SettingsFile::from_text(std::string_view text, std::string_view format)
{
    SettingsFile file;
    file.format_ = std::string(format);
    std::size_t at = 0;
    while (at < text.size())
    {
        std::size_t end = text.find('\n', at);
        if (end == std::string_view::npos)
            end = text.size();
        std::string_view line = text.substr(at, end - at);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        file.lines_.emplace_back(line);
        at = end + 1;
    }
    return file;
}

SettingsFile SettingsFile::open(const std::string &path, std::string_view format)
{
    std::string text;
    const bool read = files::read_file(path, &text, 4 << 20);
    SettingsFile file = from_text(read ? std::string_view(text) : std::string_view(), format);
    file.path_ = path;
    file.existed_ = read;
    return file;
}

// The lines a key may be on: a section's (without its header), or the whole
// file for a plain key.
bool SettingsFile::range(std::string_view section, Range *out) const
{
    if (section.empty())
    {
        *out = {0, lines_.size()};
        return true;
    }
    const bool ini = format_ == "ini";
    std::size_t begin = 0;
    bool found = false;
    for (; begin < lines_.size() && !found; ++begin)
    {
        std::string_view name;
        found = header_of(lines_[begin], &name) && (ini ? equal_ignoring_case(name, section) : name == section);
    }
    if (!found)
        return false;
    std::size_t end = begin;
    while (end < lines_.size() && trim(lines_[end]).substr(0, 1) != "[")
        ++end;
    *out = {begin, end};
    return true;
}

bool SettingsFile::get(std::string_view key, std::string *value) const
{
    std::string_view section;
    std::string_view name;
    split_key(key, &section, &name);
    Range lines;
    if (!range(section, &lines))
        return false;
    for (std::size_t i = lines.begin; i < lines.end; ++i)
    {
        KeyLine found;
        if (!match_key_line(lines_[i], name, format_ == "ini", &found))
            continue;
        *value = lines_[i].substr(found.value_begin, found.value_end - found.value_begin);
        return true;
    }
    return false;
}

void SettingsFile::set(std::string_view key, std::string_view value)
{
    std::string_view section;
    std::string_view name;
    split_key(key, &section, &name);
    Range lines;
    if (!range(section, &lines))
    {
        // A section the file doesn't have yet: at the end, after a blank line.
        if (!lines_.empty() && !trim(lines_.back()).empty())
            lines_.emplace_back();
        lines_.push_back("[" + std::string(section) + "]");
        lines_.push_back(std::string(name) + std::string(equals_style()) + std::string(value));
        return;
    }
    for (std::size_t i = lines.begin; i < lines.end; ++i)
    {
        KeyLine found;
        if (!match_key_line(lines_[i], name, format_ == "ini", &found))
            continue;
        lines_[i].replace(found.value_begin, found.value_end - found.value_begin, value);
        return;
    }
    for (std::size_t i = lines.begin; i < lines.end; ++i)
    {
        std::size_t key_at = 0;
        std::size_t value_at = 0;
        if (!match_commented_line(lines_[i], name, &key_at, &value_at))
            continue;
        lines_[i] = lines_[i].substr(key_at, value_at - key_at) + std::string(value);
        return;
    }
    // A TOML top-level key goes before the first table: after it, the key
    // would belong to that table.
    std::size_t at = lines.end;
    if (section.empty() && format_ == "toml")
    {
        at = 0;
        while (at < lines_.size() && trim(lines_[at]).substr(0, 1) != "[")
            ++at;
    }
    while (at > lines.begin && trim(lines_[at - 1]).empty())
        --at;
    const std::string line = std::string(name) + std::string(equals_style()) + std::string(value);
    lines_.insert(lines_.begin() + static_cast<std::ptrdiff_t>(at), line);
}

// How the file writes "=": a new line reads like the rest (some games don't
// trim the spaces). With nothing to copy, INI gets key=value (every reader
// takes it) and TOML its usual key = value.
std::string_view SettingsFile::equals_style() const
{
    for (const std::string &line : lines_)
    {
        std::size_t at = skip_spaces(line, 0);
        const std::size_t name_begin = at;
        while (at < line.size() && (std::isalnum(static_cast<unsigned char>(line[at])) || line[at] == '_' ||
                                    line[at] == '.' || line[at] == '-'))
            ++at;
        if (at == name_begin)
            continue;
        const std::size_t equals = skip_spaces(line, at);
        if (equals >= line.size() || line[equals] != '=')
            continue;
        const std::size_t value = skip_spaces(line, equals + 1);
        if (value >= line.size())
            continue;
        const bool tight = equals == at && value == equals + 1;
        return tight ? "=" : " = ";
    }
    return format_ == "ini" ? "=" : " = ";
}

std::string SettingsFile::text() const
{
    std::string out;
    for (const std::string &line : lines_)
    {
        out += line;
        out += '\n';
    }
    return out;
}

bool SettingsFile::save(std::string *error) const
{
    files::make_dirs(files::parent(path_));
    if (files::write_atomic(path_, text()))
        return true;
    *error = "Its settings couldn't be saved.";
    return false;
}

bool same_setting_value(std::string_view a, std::string_view b)
{
    a = unquoted(a);
    b = unquoted(b);
    double x = 0.0;
    double y = 0.0;
    if (parse_number(a, &x) && parse_number(b, &y))
        return std::fabs(x - y) < 1e-6;
    return equal_ignoring_case(a, b);
}

} // namespace rl
