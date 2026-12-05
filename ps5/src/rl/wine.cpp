// RecompLauncher for PS5 - Running a recomp's Windows build through prospero-win.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/wine.hpp"

#include "rl/files.hpp"

#include <cstdint>
#include <fcntl.h>
#include <unistd.h>

namespace rl::wine
{

namespace
{

// prospero-win's capacities (pw_app_profile.h), less the terminating byte.
constexpr std::size_t kIdMax = 64;
constexpr std::size_t kNameMax = 96;
constexpr std::size_t kPathMax = 259;
constexpr std::size_t kArgumentsMax = 512;
constexpr std::size_t kEnvMax = 5;

std::uint32_t read_u32(const unsigned char *p)
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

bool has_line_break(std::string_view text)
{
    return text.find('\n') != std::string_view::npos || text.find('\r') != std::string_view::npos;
}

// A value fits the runner's field and stays on its line.
bool fits(std::string_view value, std::size_t max, const char *what, std::string *error)
{
    if (value.size() > max)
    {
        *error = std::string(what) + " is too long for the runner";
        return false;
    }
    if (has_line_break(value))
    {
        *error = std::string(what) + " has a line break";
        return false;
    }
    return true;
}

bool env_value_ok(std::string_view value)
{
    for (const char c : value)
    {
        const bool letter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        const bool sign = c == '_' || c == '+' || c == '-' || c == ',' || c == '.' || c == '=' ||
                          c == ':' || c == '/';
        if (!letter && !sign)
            return false;
    }
    return true;
}

} // namespace

Architecture architecture_of(const std::string &path)
{
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return Architecture::unknown;
    unsigned char header[64];
    unsigned char pe[6];
    Architecture result = Architecture::unknown;
    const bool dos = ::pread(fd, header, sizeof(header), 0) == static_cast<ssize_t>(sizeof(header)) &&
                     header[0] == 'M' && header[1] == 'Z';
    const std::uint32_t offset = dos ? read_u32(header + 0x3c) : 0;
    const bool read_pe = dos && offset < (1u << 20) &&
                         ::pread(fd, pe, sizeof(pe), offset) == static_cast<ssize_t>(sizeof(pe));
    if (read_pe && pe[0] == 'P' && pe[1] == 'E' && pe[2] == 0 && pe[3] == 0)
    {
        const unsigned machine = pe[4] | (pe[5] << 8);
        if (machine == 0x8664)
            result = Architecture::pe64;
        else if (machine == 0x014c)
            result = Architecture::pe32;
    }
    ::close(fd);
    return result;
}

std::string Layout::profiles() const
{
    return files::join(root, "profiles");
}

std::string Layout::profile_path(std::string_view id) const
{
    return files::join(profiles(), std::string(id) + ".profile");
}

std::string Layout::prefix() const
{
    return files::join(root, std::string("prefixes/") + kPrefix);
}

std::string Layout::games() const
{
    return files::join(prefix(), "drive_c/Games");
}

std::string windows_path(std::string_view folder, std::string_view relative)
{
    std::string out = "C:\\Games\\";
    out += folder;
    if (relative.empty())
        return out;
    out += '\\';
    for (const char c : relative)
        out += c == '/' ? '\\' : c;
    return out;
}

std::string profile_id(std::string_view catalog_id)
{
    std::string out;
    for (const char c : catalog_id)
    {
        const char folded = (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
        const bool kept = (folded >= 'a' && folded <= 'z') || (folded >= '0' && folded <= '9') || folded == '-';
        out += kept ? folded : '-';
    }
    if (out.size() > kIdMax)
        out.resize(kIdMax);
    return out.empty() ? std::string("game") : out;
}

bool allowed_env_name(std::string_view name)
{
    if (name.empty())
        return false;
    for (const char *start : {"PW_", "DXVK_", "VKD3D_", "MESA_", "GALLIUM_", "ZINK_", "RADV_", "VK_"})
    {
        if (name.substr(0, std::string_view(start).size()) == start)
            return true;
    }
    return false;
}

std::string profile_text(const Profile &profile, std::string *error)
{
    const bool good = fits(profile.id, kIdMax, "The id", error) && fits(profile.name, kNameMax, "The name", error) &&
                      fits(profile.executable, kPathMax, "The program's path", error) &&
                      fits(profile.working_directory, kPathMax, "The folder's path", error) &&
                      fits(profile.arguments, kArgumentsMax, "The arguments", error);
    if (!good)
        return {};
    if (profile.architecture == Architecture::unknown)
    {
        *error = "The program isn't a Windows program the runner knows";
        return {};
    }
    if (profile.env.size() > kEnvMax)
    {
        *error = "At most five variables reach the game";
        return {};
    }
    for (const auto &variable : profile.env)
    {
        // With its frame counter on, the runner sets the HUD variables itself
        // and refuses a profile that sets them too.
        const bool hud = variable.first == "DXVK_HUD" || variable.first == "GALLIUM_HUD";
        if (hud && profile.show_fps)
        {
            *error = "Turn the frame counter off to set " + variable.first;
            return {};
        }
        if (!allowed_env_name(variable.first) || !env_value_ok(variable.second))
        {
            *error = "The variable " + variable.first + " can't be passed to the game";
            return {};
        }
    }
    std::string out = "; Written by RecompLauncher. It is written again before each start.\n";
    out += "[application]\n";
    out += "id = " + profile.id + "\n";
    out += "name = " + profile.name + "\n";
    out += "executable = " + profile.executable + "\n";
    out += "working_directory = " + profile.working_directory + "\n";
    if (!profile.arguments.empty())
        out += "arguments = " + profile.arguments + "\n";
    out += std::string("prefix = ") + kPrefix + "\n";
    out += "runtime = wine-wow64\n";
    out += profile.architecture == Architecture::pe32 ? "architecture = pe32\n" : "architecture = pe64\n";
    // auto: Vulkan programs reach the console's RADV through winevulkan, and
    // Direct3D 8-11 ones get Wine's own unless they ship DXVK.
    out += "graphics = auto\n";
    out += "\n[display]\n";
    out += "desktop = 1920x1080\n";
    out += "scaling = fit\n";
    out += profile.show_fps ? "show_fps = true\n" : "show_fps = false\n";
    out += "\n[input]\n";
    // The DualSense is the game's XInput controller 0, the way recomps read it.
    out += "mode = xinput\n";
    if (!profile.env.empty())
        out += "\n[debug]\n";
    for (const auto &variable : profile.env)
        out += "env = " + variable.first + "=" + variable.second + "\n";
    return out;
}

} // namespace rl::wine
