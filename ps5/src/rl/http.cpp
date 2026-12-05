// RecompLauncher for PS5 - HTTPS requests through libcurl.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/http.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <curl/curl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#if defined(__PROSPERO__)
#include "platform/ps5/console_curl.h"
#endif

namespace rl::http
{

namespace
{

constexpr const char *kUserAgent = "RecompLauncher-PS5/0.1";

struct Sink
{
    std::string *body = nullptr;
    std::FILE *file = nullptr;
    std::int64_t limit = 0;
    bool too_big = false;
    bool write_failed = false;
};

struct Watch
{
    const Progress *progress = nullptr;
    bool stopped = false;
};

std::size_t on_data(char *data, std::size_t size, std::size_t count, void *user)
{
    auto *sink = static_cast<Sink *>(user);
    const std::size_t bytes = size * count;
    if (sink->file != nullptr)
    {
        if (std::fwrite(data, 1, bytes, sink->file) != bytes)
        {
            sink->write_failed = true;
            return 0;
        }
        return bytes;
    }
    if (static_cast<std::int64_t>(sink->body->size() + bytes) > sink->limit)
    {
        sink->too_big = true;
        return 0;
    }
    sink->body->append(data, bytes);
    return bytes;
}

int on_progress(void *user, curl_off_t total, curl_off_t done, curl_off_t, curl_off_t)
{
    auto *watch = static_cast<Watch *>(user);
    if (watch->progress == nullptr || !*watch->progress)
        return 0;
    if ((*watch->progress)(static_cast<std::int64_t>(done), static_cast<std::int64_t>(total)))
        return 0;
    watch->stopped = true;
    return 1;
}

// One request; the sink says where the body goes.
bool perform(const std::string &url, Sink *sink, const Progress &progress, std::string *error)
{
    CURL *easy = curl_easy_init();
    if (easy == nullptr)
    {
        *error = "The network library couldn't start.";
        return false;
    }
#if defined(__PROSPERO__)
    console_curl_setup(easy);
#endif
    Watch watch{&progress, false};
    char message[CURL_ERROR_SIZE] = {};
    curl_easy_setopt(easy, CURLOPT_URL, url.c_str());
    curl_easy_setopt(easy, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    // Gzip from the website: the catalog is about 11 MB of JSON.
    curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 20L);
    // A stalled transfer fails instead of hanging the queue: less than
    // 1 KB/s for a minute.
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, on_data);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, sink);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, on_progress);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, &watch);
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy, CURLOPT_ERRORBUFFER, message);
    const CURLcode code = curl_easy_perform(easy);
    long status = 0;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(easy);
    if (watch.stopped)
    {
        *error = "Stopped.";
        return false;
    }
    if (sink->too_big)
    {
        *error = "The answer was larger than expected.";
        return false;
    }
    if (sink->write_failed)
    {
        *error = std::string("Writing the download failed: ") + std::strerror(errno);
        return false;
    }
    if (code != CURLE_OK)
    {
        *error = message[0] != '\0' ? message : curl_easy_strerror(code);
        return false;
    }
    if (status < 200 || status >= 300)
    {
        *error = "The server answered " + std::to_string(status) + ".";
        return false;
    }
    return true;
}

} // namespace

void init()
{
    curl_global_init(CURL_GLOBAL_DEFAULT);
}

bool get(const std::string &url, std::string *body, std::string *error, const Progress &progress,
         std::int64_t limit)
{
    body->clear();
    Sink sink;
    sink.body = body;
    sink.limit = limit;
    return perform(url, &sink, progress, error);
}

bool download(const std::string &url, const std::string &path, std::string *error,
              const Progress &progress)
{
    const std::string temporary = path + ".part";
    Sink sink;
    sink.file = std::fopen(temporary.c_str(), "wb");
    if (sink.file == nullptr)
    {
        *error = "Can't write " + temporary + ": " + std::strerror(errno);
        return false;
    }
    // Few large writes: on the console each small write to /data from an
    // elevated app has been measured at 40 to 70 ms.
    std::vector<char> buffer(4 << 20);
    std::setvbuf(sink.file, buffer.data(), _IOFBF, buffer.size());
    const bool good = perform(url, &sink, progress, error);
    const bool closed = std::fclose(sink.file) == 0;
    if (!good || !closed)
    {
        if (good)
            *error = "Writing the download failed.";
        std::remove(temporary.c_str());
        return false;
    }
    ::chmod(temporary.c_str(), 0666);
    if (std::rename(temporary.c_str(), path.c_str()) != 0)
    {
        *error = "Can't finish the download: " + std::string(std::strerror(errno));
        return false;
    }
    return true;
}

} // namespace rl::http
