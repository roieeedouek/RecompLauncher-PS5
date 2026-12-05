// RecompLauncher for PS5 - The work the screens ask for, on threads of its own.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// The frame never waits on the network or the disk. The screens call the
// request functions here and read the results back on later frames:
//
//   - one worker for the catalog, installs and file copies, one job at a time
//     (the console copies to /data at about 11 MB/s; two at once only split it);
//   - one worker for pictures: fetch, cache on disk, decode, shrink. The
//     newest request goes first, because it is what the player looks at now.
//
// Workers run on pthreads with a 1 MiB stack: a console thread's default
// stack is small, and TLS handshakes are deep.

#pragma once

#include "rl/art.hpp"
#include "rl/catalog.hpp"
#include "rl/install.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <pthread.h>
#include <string>
#include <vector>

namespace rl
{

// One install or copy, as the screens see it.
struct JobState
{
    enum class Kind : std::uint8_t
    {
        none,
        install,
        game_file,
        remove,
    };
    Kind kind = Kind::none;
    std::string game_id;
    bool running = false;
    Progress progress;
    // Set when a job ends; serial changes so a screen notices each ending once.
    bool ok = false;
    std::string message;
    std::uint64_t serial = 0;
};

struct CatalogState
{
    std::shared_ptr<const Catalog> catalog; // null until the first one is read
    bool loading = false;
    bool offline = false; // the copy on disk, because the site couldn't be reached
    std::string error;
    std::uint64_t revision = 0;
};

class Service
{
  public:
    explicit Service(Places places);
    ~Service();
    Service(const Service &) = delete;
    Service &operator=(const Service &) = delete;

    void start();
    void stop();

    // Where a game can be installed: the drop folder and the drives with a
    // playden/import folder, as of the last rescan.
    std::vector<std::string> import_roots() const;

    // ---- catalog ----
    // Reads the copy on disk at once, then the site's when it is older than
    // an hour (or always, with force).
    void refresh_catalog(bool force);
    CatalogState catalog() const;

    // ---- what is installed ----
    void rescan();
    std::vector<Installed> installed() const;
    std::uint64_t installed_revision() const;

    // ---- jobs (one at a time; a request while one runs is refused) ----
    bool install(const Game &game, const std::string &import_root);
    bool add_game_file(const Installed &installed, const Game &game, const std::string &source);
    bool remove(const Installed &installed);
    void cancel_job();
    JobState job() const;

    // ---- pictures ----
    // Asks for url scaled to fill width x height. Requests already waiting
    // move to the front; the queue forgets the oldest past a few dozen.
    void want_picture(const std::string &url, int width, int height);
    // A decoded picture, ready to become a texture on the frame's thread.
    bool take_picture(std::string *url, art::Image *image);

  private:
    struct Worker
    {
        pthread_t thread{};
        bool started = false;
    };
    struct PictureRequest
    {
        std::string url;
        int width = 0;
        int height = 0;
    };

    static void *run_jobs(void *self);
    static void *run_pictures(void *self);
    void jobs_loop();
    void pictures_loop();
    bool start_job(JobState::Kind kind, const std::string &game_id, std::function<bool(std::string *)> work);
    void load_catalog(bool force);
    void finish_job(bool ok, const std::string &message);

    Places places_;
    std::atomic<bool> stopping_{false};
    std::atomic<bool> cancel_{false};

    mutable std::mutex mutex_;
    std::condition_variable jobs_wake_;
    std::condition_variable pictures_wake_;
    std::deque<std::function<void()>> jobs_;
    std::deque<PictureRequest> picture_requests_;
    std::deque<std::pair<std::string, art::Image>> pictures_ready_;
    CatalogState catalog_;
    std::vector<Installed> installed_;
    std::uint64_t installed_revision_ = 0;
    JobState job_;

    Worker jobs_worker_;
    Worker pictures_worker_;
};

} // namespace rl
