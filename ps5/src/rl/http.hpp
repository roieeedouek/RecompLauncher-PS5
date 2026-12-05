// RecompLauncher for PS5 - HTTPS requests through libcurl.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// libcurl and not the console's sceHttp: once the app has /data access
// (elevated), sceHttp refuses every public certificate. On the console each
// handle also gets console_curl_setup() (resolver, sockets, CA list).
// Calls block; run them on a worker thread, never on the frame.

#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace rl::http
{

// Once, before any request and before other threads start.
void init();

// progress(done, total) during a transfer; total is 0 when the server doesn't
// say. Returning false stops it.
using Progress = std::function<bool(std::int64_t done, std::int64_t total)>;

// A GET into memory (at most limit bytes).
bool get(const std::string &url, std::string *body, std::string *error,
         const Progress &progress = {}, std::int64_t limit = 64 << 20);

// A GET into a file, written beside it and renamed into place when complete.
bool download(const std::string &url, const std::string &path, std::string *error,
              const Progress &progress = {});

} // namespace rl::http
