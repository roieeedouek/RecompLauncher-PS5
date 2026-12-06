// RecompLauncher for PS5 - Files and folders, through plain POSIX calls.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/files.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#if defined(__PROSPERO__)
#include <sys/mount.h>
#else
#include <sys/statvfs.h>
#endif
#include <unistd.h>

namespace rl::files
{

namespace
{

constexpr std::size_t kChunk = 1 << 20;

bool write_all(int fd, const char *data, std::size_t size)
{
    while (size > 0)
    {
        const ssize_t wrote = ::write(fd, data, size);
        if (wrote < 0 && errno == EINTR)
            continue;
        if (wrote <= 0)
            return false;
        data += wrote;
        size -= static_cast<std::size_t>(wrote);
    }
    return true;
}

} // namespace

bool exists(const std::string &path)
{
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

bool is_dir(const std::string &path)
{
    struct stat info{};
    return ::stat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

bool is_file(const std::string &path)
{
    struct stat info{};
    return ::stat(path.c_str(), &info) == 0 && S_ISREG(info.st_mode);
}

std::int64_t size_of(const std::string &path)
{
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode))
        return -1;
    return static_cast<std::int64_t>(info.st_size);
}

bool make_dirs(const std::string &path)
{
    if (path.empty())
        return false;
    if (is_dir(path))
        return true;
    std::string partial;
    std::size_t at = 0;
    while (at <= path.size())
    {
        std::size_t slash = path.find('/', at);
        if (slash == std::string::npos)
            slash = path.size();
        partial = path.substr(0, slash);
        at = slash + 1;
        if (partial.empty() || is_dir(partial))
            continue;
        if (::mkdir(partial.c_str(), 0777) != 0 && errno != EEXIST)
            return false;
        // The umask would take the group and other bits back off.
        ::chmod(partial.c_str(), 0777);
    }
    return is_dir(path);
}

bool remove_tree(const std::string &path)
{
    struct stat info{};
    if (::lstat(path.c_str(), &info) != 0)
        return errno == ENOENT;
    if (!S_ISDIR(info.st_mode))
        return ::unlink(path.c_str()) == 0;
    for (const Entry &entry : list(path))
        remove_tree(join(path, entry.name));
    return ::rmdir(path.c_str()) == 0;
}

std::vector<Entry> list(const std::string &path)
{
    int error = 0;
    return list(path, &error);
}

std::vector<Entry> list(const std::string &path, int *error)
{
    std::vector<Entry> out;
    *error = 0;
    DIR *dir = ::opendir(path.c_str());
    if (dir == nullptr)
    {
        *error = errno != 0 ? errno : EIO;
        return out;
    }
    // readdir ends the list and reports a failure both with nullptr: only
    // errno tells them apart.
    for (;;)
    {
        errno = 0;
        const dirent *item = ::readdir(dir);
        if (item == nullptr)
        {
            *error = errno;
            break;
        }
        const std::string name = item->d_name;
        if (name == "." || name == "..")
            continue;
        // d_type is DT_UNKNOWN on some file systems (exFAT on the console).
        out.push_back({name, is_dir(join(path, name))});
    }
    ::closedir(dir);
    return out;
}

bool read_file(const std::string &path, std::string *out, std::int64_t limit)
{
    out->clear();
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return false;
    char buffer[64 * 1024];
    bool good = true;
    for (;;)
    {
        const ssize_t got = ::read(fd, buffer, sizeof(buffer));
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0)
            good = false;
        if (got <= 0)
            break;
        out->append(buffer, static_cast<std::size_t>(got));
        if (static_cast<std::int64_t>(out->size()) > limit)
        {
            good = false;
            break;
        }
    }
    ::close(fd);
    return good;
}

bool write_atomic(const std::string &path, std::string_view data)
{
    const std::string temporary = path + ".part";
    const int fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    const bool wrote = write_all(fd, data.data(), data.size());
    const bool closed = ::close(fd) == 0;
    if (!wrote || !closed)
    {
        ::unlink(temporary.c_str());
        return false;
    }
    ::chmod(temporary.c_str(), 0666);
    return ::rename(temporary.c_str(), path.c_str()) == 0;
}

bool copy_file(const std::string &from, const std::string &to, const Progress &progress,
               std::string *error)
{
    const int in = ::open(from.c_str(), O_RDONLY);
    if (in < 0)
    {
        *error = "Can't open " + from + ": " + std::strerror(errno);
        return false;
    }
    const std::int64_t total = size_of(from);
    const std::string temporary = to + ".part";
    const int out = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (out < 0)
    {
        *error = "Can't write " + to + ": " + std::strerror(errno);
        ::close(in);
        return false;
    }
    std::vector<char> buffer(kChunk);
    std::int64_t done = 0;
    bool good = true;
    for (;;)
    {
        const ssize_t got = ::read(in, buffer.data(), buffer.size());
        if (got < 0 && errno == EINTR)
            continue;
        if (got < 0)
        {
            *error = "Reading " + from + " failed: " + std::strerror(errno);
            good = false;
        }
        if (got <= 0)
            break;
        if (!write_all(out, buffer.data(), static_cast<std::size_t>(got)))
        {
            *error = "Writing " + to + " failed: " + std::strerror(errno);
            good = false;
            break;
        }
        done += got;
        if (progress && !progress(done, total))
        {
            *error = "Stopped.";
            good = false;
            break;
        }
    }
    ::close(in);
    good = ::close(out) == 0 && good;
    if (!good)
    {
        ::unlink(temporary.c_str());
        return false;
    }
    ::chmod(temporary.c_str(), 0666);
    if (::rename(temporary.c_str(), to.c_str()) != 0)
    {
        *error = "Can't finish " + to + ": " + std::strerror(errno);
        return false;
    }
    return true;
}

bool copy_tree(const std::string &from, const std::string &to, const Progress &progress, std::string *error)
{
    const std::vector<std::string> paths = walk(from);
    std::int64_t total = 0;
    for (const std::string &relative : paths)
        total += std::max<std::int64_t>(0, size_of(join(from, relative)));
    if (!make_dirs(to))
    {
        *error = "Can't make " + to + ".";
        return false;
    }
    std::int64_t before = 0;
    for (const std::string &relative : paths)
    {
        const std::string target = join(to, relative);
        if (!make_dirs(parent(target)))
        {
            *error = "Can't make the folder for " + relative + ".";
            return false;
        }
        const auto step = [&](std::int64_t done, std::int64_t)
        {
            return !progress || progress(before + done, total);
        };
        if (!copy_file(join(from, relative), target, step, error))
            return false;
        before += std::max<std::int64_t>(0, size_of(target));
    }
    // Empty folders (a prefix's user folders) are part of the tree too.
    std::vector<std::string> pending{""};
    while (!pending.empty())
    {
        const std::string relative = pending.back();
        pending.pop_back();
        for (const Entry &entry : list(relative.empty() ? from : join(from, relative)))
        {
            if (!entry.dir)
                continue;
            const std::string path = relative.empty() ? entry.name : relative + "/" + entry.name;
            make_dirs(join(to, path));
            pending.push_back(path);
        }
    }
    return true;
}

bool same_volume(const std::string &a, const std::string &b)
{
    struct stat first{};
    struct stat second{};
    if (::stat(a.c_str(), &first) != 0 || ::stat(b.c_str(), &second) != 0)
        return false;
    return first.st_dev == second.st_dev;
}

#if defined(__PROSPERO__)
extern "C" int sceKernelDlsym(int handle, const char *symbol, void **address);

namespace
{

using Fstatfs = int (*)(int, struct statfs *);

// The statvfs, statfs and fstatfs imports link but are absent in an app
// process (the call jumps to nothing); libkernel's own _fstatfs export works
// once it is looked up by name (Playden does the same: install_volumes.cpp).
Fstatfs resolved_fstatfs()
{
    static const Fstatfs query = []
    {
        void *symbol = nullptr;
        if (sceKernelDlsym(0x2001, "_fstatfs", &symbol) != 0)
            return Fstatfs{};
        return reinterpret_cast<Fstatfs>(symbol);
    }();
    return query;
}

// Console storage refuses writes while it still reports about 5 GB free: the
// PS5 keeps that for itself (Playden measured it).
constexpr std::int64_t kConsoleReserve = 6ll << 30;

} // namespace
#endif

std::int64_t free_space(const std::string &path)
{
#if defined(__PROSPERO__)
    const Fstatfs query = resolved_fstatfs();
    if (query == nullptr)
        return -1;
    const int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0)
        return -1;
    struct statfs info{};
    const bool good = query(fd, &info) == 0;
    ::close(fd);
    if (!good || info.f_bavail < 0)
        return -1;
    std::int64_t room = static_cast<std::int64_t>(info.f_bavail) * static_cast<std::int64_t>(info.f_bsize);
    if (path.compare(0, 6, "/data/") == 0 || path == "/data")
        room = room > kConsoleReserve ? room - kConsoleReserve : 0;
    return room;
#else
    struct statvfs info{};
    if (::statvfs(path.c_str(), &info) != 0)
        return -1;
    return static_cast<std::int64_t>(info.f_bavail) * static_cast<std::int64_t>(info.f_frsize);
#endif
}

std::string join(std::string_view folder, std::string_view name)
{
    std::string out(folder);
    if (!out.empty() && out.back() != '/')
        out.push_back('/');
    out.append(name);
    return out;
}

std::string parent(std::string_view path)
{
    const std::size_t slash = path.find_last_of('/');
    if (slash == std::string_view::npos)
        return {};
    if (slash == 0)
        return "/";
    return std::string(path.substr(0, slash));
}

std::string base_name(std::string_view path)
{
    const std::size_t slash = path.find_last_of('/');
    if (slash == std::string_view::npos)
        return std::string(path);
    return std::string(path.substr(slash + 1));
}

std::vector<std::string> walk(const std::string &root)
{
    std::vector<std::string> out;
    std::vector<std::string> pending{""};
    while (!pending.empty())
    {
        const std::string relative = pending.back();
        pending.pop_back();
        const std::string folder = relative.empty() ? root : join(root, relative);
        for (const Entry &entry : list(folder))
        {
            const std::string path = relative.empty() ? entry.name : relative + "/" + entry.name;
            if (entry.dir)
                pending.push_back(path);
            else
                out.push_back(path);
        }
    }
    return out;
}

} // namespace rl::files
