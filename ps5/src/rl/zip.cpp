// RecompLauncher for PS5 - Unpacking a recomp's .zip.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/zip.hpp"

#include "rl/files.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

namespace rl::zip
{

namespace
{

constexpr std::uint32_t kEndSignature = 0x06054b50;
constexpr std::uint32_t kZip64EndSignature = 0x06064b50;
constexpr std::uint32_t kZip64LocatorSignature = 0x07064b50;
constexpr std::uint32_t kCentralSignature = 0x02014b50;
constexpr std::uint32_t kLocalSignature = 0x04034b50;
constexpr std::size_t kChunk = 256 * 1024;

std::uint16_t u16(const unsigned char *p)
{
    return static_cast<std::uint16_t>(p[0] | (p[1] << 8));
}

std::uint32_t u32(const unsigned char *p)
{
    return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) | (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint64_t u64(const unsigned char *p)
{
    return static_cast<std::uint64_t>(u32(p)) | (static_cast<std::uint64_t>(u32(p + 4)) << 32);
}

// A file read by offset, closed when it goes out of scope.
class File
{
  public:
    explicit File(const std::string &path) : fd_(::open(path.c_str(), O_RDONLY))
    {
    }
    ~File()
    {
        if (fd_ >= 0)
            ::close(fd_);
    }
    File(const File &) = delete;
    File &operator=(const File &) = delete;

    bool good() const
    {
        return fd_ >= 0;
    }
    std::int64_t size() const
    {
        return ::lseek(fd_, 0, SEEK_END);
    }
    bool read_at(std::uint64_t offset, void *out, std::size_t size) const
    {
        auto *bytes = static_cast<char *>(out);
        while (size > 0)
        {
            const ssize_t got = ::pread(fd_, bytes, size, static_cast<off_t>(offset));
            if (got < 0 && errno == EINTR)
                continue;
            if (got <= 0)
                return false;
            bytes += got;
            offset += static_cast<std::uint64_t>(got);
            size -= static_cast<std::size_t>(got);
        }
        return true;
    }

  private:
    int fd_;
};

// Zip64 keeps a value in the extra field when its 32-bit slot is all ones,
// in this order: size, packed size, local header offset.
void read_zip64_extra(const unsigned char *extra, std::size_t length, Entry *entry,
                      bool size_full, bool packed_full, bool offset_full)
{
    std::size_t at = 0;
    while (at + 4 <= length)
    {
        const std::uint16_t id = u16(extra + at);
        const std::uint16_t field = u16(extra + at + 2);
        const unsigned char *data = extra + at + 4;
        at += 4 + field;
        if (id != 0x0001 || at > length)
            continue;
        std::size_t read = 0;
        if (size_full && read + 8 <= field)
        {
            entry->size = u64(data + read);
            read += 8;
        }
        if (packed_full && read + 8 <= field)
        {
            entry->packed = u64(data + read);
            read += 8;
        }
        if (offset_full && read + 8 <= field)
            entry->local_offset = u64(data + read);
        return;
    }
}

bool write_all(int fd, const unsigned char *data, std::size_t size)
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

// Unpacks one entry's data, which starts at data_offset, into out.
bool unpack(const File &file, const Entry &entry, std::uint64_t data_offset, int out,
            const std::function<bool(std::uint64_t)> &wrote, std::string *error)
{
    std::vector<unsigned char> in(kChunk);
    std::vector<unsigned char> buffer(kChunk);
    std::uint32_t crc = static_cast<std::uint32_t>(crc32(0L, Z_NULL, 0));
    std::uint64_t left = entry.packed;
    std::uint64_t offset = data_offset;
    if (entry.method == 0)
    {
        while (left > 0)
        {
            const std::size_t take = left < kChunk ? static_cast<std::size_t>(left) : kChunk;
            if (!file.read_at(offset, in.data(), take))
            {
                *error = "The archive ends early.";
                return false;
            }
            crc = static_cast<std::uint32_t>(crc32(crc, in.data(), static_cast<uInt>(take)));
            if (!write_all(out, in.data(), take))
            {
                *error = std::string("Writing failed: ") + std::strerror(errno);
                return false;
            }
            offset += take;
            left -= take;
            if (!wrote(take))
            {
                *error = "Stopped.";
                return false;
            }
        }
    }
    else
    {
        z_stream stream{};
        // Negative window bits: raw deflate, no zlib header, as zip stores it.
        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
        {
            *error = "The unpacker couldn't start.";
            return false;
        }
        int status = Z_OK;
        while (status != Z_STREAM_END)
        {
            if (stream.avail_in == 0 && left > 0)
            {
                const std::size_t take = left < kChunk ? static_cast<std::size_t>(left) : kChunk;
                if (!file.read_at(offset, in.data(), take))
                {
                    inflateEnd(&stream);
                    *error = "The archive ends early.";
                    return false;
                }
                offset += take;
                left -= take;
                stream.next_in = in.data();
                stream.avail_in = static_cast<uInt>(take);
            }
            stream.next_out = buffer.data();
            stream.avail_out = static_cast<uInt>(buffer.size());
            status = inflate(&stream, Z_NO_FLUSH);
            const bool stuck = status == Z_BUF_ERROR && stream.avail_in == 0 && left == 0;
            if ((status != Z_OK && status != Z_STREAM_END && status != Z_BUF_ERROR) || stuck)
            {
                inflateEnd(&stream);
                *error = "A file in the archive is damaged: " + entry.name;
                return false;
            }
            const std::size_t produced = buffer.size() - stream.avail_out;
            crc = static_cast<std::uint32_t>(crc32(crc, buffer.data(), static_cast<uInt>(produced)));
            if (!write_all(out, buffer.data(), produced))
            {
                inflateEnd(&stream);
                *error = std::string("Writing failed: ") + std::strerror(errno);
                return false;
            }
            if (!wrote(produced))
            {
                inflateEnd(&stream);
                *error = "Stopped.";
                return false;
            }
        }
        inflateEnd(&stream);
    }
    if (crc != entry.crc)
    {
        *error = "A file in the archive doesn't match its checksum: " + entry.name;
        return false;
    }
    return true;
}

} // namespace

bool safe_name(std::string_view name)
{
    if (name.empty() || name.front() == '/')
        return false;
    if (name.size() >= 2 && name[1] == ':')
        return false;
    std::size_t at = 0;
    while (at <= name.size())
    {
        std::size_t slash = name.find('/', at);
        if (slash == std::string_view::npos)
            slash = name.size();
        const std::string_view part = name.substr(at, slash - at);
        if (part == "..")
            return false;
        at = slash + 1;
    }
    return true;
}

bool read_entries(const std::string &path, std::vector<Entry> *out, std::string *error)
{
    out->clear();
    File file(path);
    if (!file.good())
    {
        *error = "Can't open the download.";
        return false;
    }
    const std::int64_t size = file.size();
    // The end record is 22 bytes plus a comment of up to 64 KiB.
    const std::uint64_t window = static_cast<std::uint64_t>(size < 65557 ? size : 65557);
    if (size < 22)
    {
        *error = "The download isn't a zip archive.";
        return false;
    }
    std::vector<unsigned char> tail(window);
    const std::uint64_t tail_start = static_cast<std::uint64_t>(size) - window;
    if (!file.read_at(tail_start, tail.data(), tail.size()))
    {
        *error = "Can't read the download.";
        return false;
    }
    std::int64_t end = -1;
    for (std::int64_t i = static_cast<std::int64_t>(window) - 22; i >= 0; --i)
    {
        if (u32(tail.data() + i) == kEndSignature)
        {
            end = i;
            break;
        }
    }
    if (end < 0)
    {
        *error = "The download isn't a zip archive.";
        return false;
    }
    const unsigned char *record = tail.data() + end;
    std::uint64_t count = u16(record + 10);
    std::uint64_t directory_size = u32(record + 12);
    std::uint64_t directory_offset = u32(record + 16);
    // A Zip64 archive puts a locator just before the end record.
    if (end >= 20 && u32(record - 20) == kZip64LocatorSignature)
    {
        const std::uint64_t zip64_end = u64(record - 20 + 8);
        unsigned char big[56];
        if (file.read_at(zip64_end, big, sizeof(big)) && u32(big) == kZip64EndSignature)
        {
            count = u64(big + 32);
            directory_size = u64(big + 40);
            directory_offset = u64(big + 48);
        }
    }
    if (directory_offset + directory_size > static_cast<std::uint64_t>(size) ||
        directory_size > (256u << 20))
    {
        *error = "The archive's file list is damaged.";
        return false;
    }
    std::vector<unsigned char> directory(static_cast<std::size_t>(directory_size));
    if (!file.read_at(directory_offset, directory.data(), directory.size()))
    {
        *error = "Can't read the archive's file list.";
        return false;
    }
    std::size_t at = 0;
    for (std::uint64_t i = 0; i < count; ++i)
    {
        if (at + 46 > directory.size() || u32(directory.data() + at) != kCentralSignature)
        {
            *error = "The archive's file list is damaged.";
            return false;
        }
        const unsigned char *header = directory.data() + at;
        const std::uint16_t name_length = u16(header + 28);
        const std::uint16_t extra_length = u16(header + 30);
        const std::uint16_t comment_length = u16(header + 32);
        if (at + 46 + name_length + extra_length + comment_length > directory.size())
        {
            *error = "The archive's file list is damaged.";
            return false;
        }
        Entry entry;
        entry.method = u16(header + 10);
        entry.crc = u32(header + 16);
        entry.packed = u32(header + 20);
        entry.size = u32(header + 24);
        entry.local_offset = u32(header + 42);
        read_zip64_extra(header + 46 + name_length, extra_length, &entry,
                         entry.size == 0xFFFFFFFFu, entry.packed == 0xFFFFFFFFu,
                         entry.local_offset == 0xFFFFFFFFu);
        entry.name.assign(reinterpret_cast<const char *>(header + 46), name_length);
        for (char &c : entry.name)
        {
            if (c == '\\')
                c = '/';
        }
        while (entry.name.substr(0, 2) == "./")
            entry.name.erase(0, 2);
        entry.dir = !entry.name.empty() && entry.name.back() == '/';
        if (entry.dir)
            entry.name.pop_back();
        at += 46 + name_length + extra_length + comment_length;
        if (entry.name.empty())
            continue;
        if (!safe_name(entry.name))
        {
            *error = "The archive has a file that would land outside its folder: " + entry.name;
            return false;
        }
        if (entry.method != 0 && entry.method != 8)
        {
            *error = "The archive uses a packing method this version can't open (" +
                     std::to_string(entry.method) + ").";
            return false;
        }
        out->push_back(entry);
    }
    return true;
}

std::string single_top_folder(const std::vector<Entry> &entries)
{
    std::string top;
    for (const Entry &entry : entries)
    {
        const std::size_t slash = entry.name.find('/');
        // A file at the top level: nothing to strip.
        if (slash == std::string::npos && !entry.dir)
            return {};
        const std::string first = slash == std::string::npos ? entry.name : entry.name.substr(0, slash);
        if (top.empty())
            top = first;
        if (first != top)
            return {};
    }
    return top;
}

bool extract(const std::string &path, const std::string &target, const std::string &strip,
             const Progress &progress, std::string *error)
{
    std::vector<Entry> entries;
    if (!read_entries(path, &entries, error))
        return false;
    File file(path);
    if (!file.good() || !files::make_dirs(target))
    {
        *error = "Can't make the game's folder.";
        return false;
    }
    std::uint64_t total = 0;
    for (const Entry &entry : entries)
        total += entry.size;
    std::uint64_t done = 0;
    const std::string prefix = strip.empty() ? std::string() : strip + "/";
    for (const Entry &entry : entries)
    {
        std::string name = entry.name;
        if (!prefix.empty() && name.compare(0, prefix.size(), prefix) == 0)
            name.erase(0, prefix.size());
        else if (!strip.empty() && name == strip)
            continue;
        if (name.empty())
            continue;
        const std::string destination = files::join(target, name);
        if (entry.dir)
        {
            if (!files::make_dirs(destination))
            {
                *error = "Can't make the folder " + name;
                return false;
            }
            continue;
        }
        if (!files::make_dirs(files::parent(destination)))
        {
            *error = "Can't make the folder for " + name;
            return false;
        }
        unsigned char local[30];
        if (!file.read_at(entry.local_offset, local, sizeof(local)) || u32(local) != kLocalSignature)
        {
            *error = "The archive is damaged at " + entry.name;
            return false;
        }
        const std::uint64_t data_offset = entry.local_offset + 30 + u16(local + 26) + u16(local + 28);
        const int out = ::open(destination.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (out < 0)
        {
            *error = "Can't write " + name + ": " + std::strerror(errno);
            return false;
        }
        const auto wrote = [&](std::uint64_t bytes)
        {
            done += bytes;
            return !progress || progress(done, total);
        };
        const bool good = unpack(file, entry, data_offset, out, wrote, error);
        const bool closed = ::close(out) == 0;
        if (!good || !closed)
        {
            if (good)
                *error = "Writing " + name + " failed.";
            return false;
        }
        ::chmod(destination.c_str(), 0666);
    }
    return true;
}

} // namespace rl::zip
