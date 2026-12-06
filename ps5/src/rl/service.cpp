// RecompLauncher for PS5 - The work the screens ask for, on threads of its own.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/service.hpp"

#include "rl/files.hpp"
#include "rl/http.hpp"
#include "rl/play.hpp"

#include <algorithm>
#include <sys/stat.h>
#include <ctime>

namespace rl
{

namespace
{

constexpr std::size_t kWorkerStack = 1 << 20;
constexpr std::size_t kMaxPictureRequests = 48;
constexpr std::size_t kMaxPicturesReady = 16;
// The list is read from the site again after this long (seconds).
constexpr std::time_t kCatalogFresh = 3600;

std::time_t modified(const std::string &path)
{
    struct stat info{};
    if (::stat(path.c_str(), &info) != 0)
        return 0;
    return info.st_mtime;
}

bool start_thread(pthread_t *thread, void *(*entry)(void *), void *argument)
{
    pthread_attr_t attributes;
    pthread_attr_init(&attributes);
    pthread_attr_setstacksize(&attributes, kWorkerStack);
    const bool good = pthread_create(thread, &attributes, entry, argument) == 0;
    pthread_attr_destroy(&attributes);
    return good;
}

} // namespace

Service::Service(Places places, wine::Layout layout, std::string wine_template)
    : places_(std::move(places)), layout_(std::move(layout)), wine_template_(std::move(wine_template))
{
}

Service::~Service()
{
    stop();
}

void Service::start()
{
    files::make_dirs(places_.cache_folder());
    files::make_dirs(places_.art_folder());
    jobs_worker_.started = start_thread(&jobs_worker_.thread, &Service::run_jobs, this);
    pictures_worker_.started = start_thread(&pictures_worker_.thread, &Service::run_pictures, this);
}

void Service::stop()
{
    stopping_ = true;
    cancel_ = true;
    jobs_wake_.notify_all();
    pictures_wake_.notify_all();
    if (jobs_worker_.started)
        pthread_join(jobs_worker_.thread, nullptr);
    if (pictures_worker_.started)
        pthread_join(pictures_worker_.thread, nullptr);
    jobs_worker_.started = false;
    pictures_worker_.started = false;
}

void *Service::run_jobs(void *self)
{
    static_cast<Service *>(self)->jobs_loop();
    return nullptr;
}

void *Service::run_pictures(void *self)
{
    static_cast<Service *>(self)->pictures_loop();
    return nullptr;
}

void Service::jobs_loop()
{
    for (;;)
    {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            jobs_wake_.wait(lock, [&] { return stopping_.load() || !jobs_.empty(); });
            if (stopping_)
                return;
            task = std::move(jobs_.front());
            jobs_.pop_front();
        }
        task();
    }
}

void Service::pictures_loop()
{
    for (;;)
    {
        PictureRequest request;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            const auto has_room = [&] { return pictures_ready_.size() < kMaxPicturesReady; };
            pictures_wake_.wait(lock, [&]
                                { return stopping_.load() || (!picture_requests_.empty() && has_room()); });
            if (stopping_)
                return;
            request = picture_requests_.front();
            picture_requests_.pop_front();
        }
        const std::string cached = art::cache_path(places_.art_folder(), request.url);
        std::string bytes;
        std::string error;
        bool have = files::read_file(cached, &bytes, 32 << 20);
        if (!have && http::get(request.url, &bytes, &error, {}, 32 << 20))
        {
            files::write_atomic(cached, bytes);
            have = true;
        }
        art::Image image;
        // A picture that can't be had gets an empty image, so the screen
        // stops asking and keeps its placeholder.
        if (have && art::decode(bytes, &image, &error))
            image = art::fill(image, request.width, request.height);
        else
            image = art::Image();
        std::lock_guard<std::mutex> lock(mutex_);
        pictures_ready_.emplace_back(request.url, std::move(image));
    }
}

// ---- catalog ----

void Service::load_catalog(bool force)
{
    const std::string path = files::join(places_.cache_folder(), "pc-catalog.json");
    const auto publish = [&](const std::string &text, bool offline, const std::string &problem)
    {
        auto catalog = std::make_shared<Catalog>();
        std::string error;
        const bool parsed = parse_catalog(text, catalog.get(), &error);
        std::lock_guard<std::mutex> lock(mutex_);
        if (parsed)
        {
            catalog_.catalog = catalog;
            catalog_.offline = offline;
            catalog_.error = problem;
        }
        else
        {
            catalog_.error = "The list couldn't be read: " + error;
        }
        ++catalog_.revision;
        return parsed;
    };

    std::string text;
    const bool on_disk = files::read_file(path, &text);
    const bool fresh = on_disk && std::time(nullptr) - modified(path) < kCatalogFresh;
    if (on_disk)
        publish(text, false, {});
    if (fresh && !force)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        catalog_.loading = false;
        return;
    }
    std::string downloaded;
    std::string error;
    if (http::get(places_.catalog_url(), &downloaded, &error) && publish(downloaded, false, {}))
    {
        files::write_atomic(path, downloaded);
    }
    else
    {
        std::lock_guard<std::mutex> lock(mutex_);
        catalog_.offline = on_disk;
        catalog_.error = "recomplauncher.com couldn't be reached: " + error;
        ++catalog_.revision;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    catalog_.loading = false;
}

void Service::refresh_catalog(bool force)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (catalog_.loading)
        return;
    catalog_.loading = true;
    jobs_.emplace_back([this, force] { load_catalog(force); });
    jobs_wake_.notify_one();
}

CatalogState Service::catalog() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return catalog_;
}

// ---- installed ----

void Service::rescan()
{
    std::lock_guard<std::mutex> lock(mutex_);
    jobs_.emplace_back(
        [this]
        {
            std::vector<Installed> found = scan(places_);
            std::lock_guard<std::mutex> inner(mutex_);
            installed_ = std::move(found);
            ++installed_revision_;
        });
    jobs_wake_.notify_one();
}

std::vector<Installed> Service::installed() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return installed_;
}

std::uint64_t Service::installed_revision() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return installed_revision_;
}

// ---- jobs ----

void Service::finish_job(bool ok, const std::string &message)
{
    std::vector<Installed> found = scan(places_);
    std::lock_guard<std::mutex> lock(mutex_);
    job_.running = false;
    job_.ok = ok;
    job_.message = message;
    ++job_.serial;
    installed_ = std::move(found);
    ++installed_revision_;
}

bool Service::start_job(JobState::Kind kind, const std::string &game_id,
                        std::function<bool(std::string *)> work)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (job_.running)
        return false;
    job_.kind = kind;
    job_.game_id = game_id;
    job_.running = true;
    job_.progress = Progress();
    job_.message.clear();
    cancel_ = false;
    jobs_.emplace_back(
        [this, work]
        {
            std::string error;
            const bool ok = work(&error);
            finish_job(ok, error);
        });
    jobs_wake_.notify_one();
    return true;
}

bool Service::install(const Game &game)
{
    return start_job(JobState::Kind::install, game.id,
                     [this, game](std::string *error)
                     {
                         const auto report = [this](const Progress &progress)
                         {
                             std::lock_guard<std::mutex> lock(mutex_);
                             job_.progress = progress;
                         };
                         Installed installed;
                         if (!rl::install(game, places_, report, cancel_, &installed, error))
                             return false;
                         *error = needs_game_file(installed, game) ? installed.name + " is installed. Add your game file to play."
                                                                   : installed.name + " is installed.";
                         return true;
                     });
}

bool Service::set_game_file(const Installed &installed, const Game &game, const std::string &source)
{
    return start_job(JobState::Kind::game_file, game.id,
                     [this, installed, game, source](std::string *error)
                     {
                         const auto report = [this](const Progress &progress)
                         {
                             std::lock_guard<std::mutex> lock(mutex_);
                             job_.progress = progress;
                         };
                         if (!rl::set_game_file(installed, game, source, report, cancel_, error))
                             return false;
                         *error = files::base_name(source) + " is set up.";
                         return true;
                     });
}

bool Service::set_launch_options(const Installed &installed, const std::string &text)
{
    return start_job(JobState::Kind::options, installed.id,
                     [installed, text](std::string *error)
                     {
                         if (!rl::set_launch_options(installed, text, error))
                             return false;
                         *error = "Launch options saved.";
                         return true;
                     });
}

bool Service::set_program_choice(const Installed &installed, const std::string &program)
{
    return start_job(JobState::Kind::options, installed.id,
                     [installed, program](std::string *error)
                     {
                         if (!rl::set_program_choice(installed, program, error))
                             return false;
                         *error = program.empty() ? "Play runs the game the way its release says."
                                                  : "Play runs " + files::base_name(program) + ".";
                         return true;
                     });
}

bool Service::set_share_cpu(const Installed &installed, bool on)
{
    return start_job(JobState::Kind::options, installed.id,
                     [installed, on](std::string *error)
                     {
                         if (!rl::set_share_cpu(installed, on, error))
                             return false;
                         *error = on ? "Its threads take turns on the CPUs." : "Its threads run as they ask.";
                         return true;
                     });
}

bool Service::set_pad_pointer(const Installed &installed, bool on)
{
    return start_job(JobState::Kind::options, installed.id,
                     [installed, on](std::string *error)
                     {
                         if (!rl::set_pad_pointer(installed, on, error))
                             return false;
                         *error = on ? "The right stick moves the pointer; a touchpad click clicks."
                                     : "The pad is only the game's controller.";
                         return true;
                     });
}

bool Service::set_input_path(const Installed &installed, const std::string &input_id, const std::string &source)
{
    return start_job(JobState::Kind::game_file, installed.id,
                     [installed, input_id, source](std::string *message)
                     {
                         if (!rl::set_input_path(installed, input_id, source, message))
                             return false;
                         *message = files::base_name(source) + " is set up.";
                         return true;
                     });
}

bool Service::set_setting(const Installed &installed, const std::string &setting_id, int choice)
{
    return start_job(JobState::Kind::options, installed.id,
                     [installed, setting_id, choice](std::string *message)
                     { return rl::choose_setting(installed, setting_id, choice, message); });
}

bool Service::play(const Installed &installed, const Game &game, bool setup)
{
    return start_job(JobState::Kind::play, installed.id,
                     [this, installed, game, setup](std::string *error)
                     {
                         const auto report = [this](const Progress &progress)
                         {
                             std::lock_guard<std::mutex> lock(mutex_);
                             job_.progress = progress;
                         };
                         const PlayStep step = setup ? PlayStep::setup : next_step(installed);
                         PlayPlan plan;
                         if (!make_plan(installed, game, step, &plan, error))
                             return false;
                         if (!ensure_prefix(wine_template_, layout_, report, cancel_, error))
                             return false;
                         if (!plan.make_folder.empty())
                             files::make_dirs(plan.make_folder);
                         if (!write_profile(layout_, plan.profile, error))
                             return false;
                         if (!wine::set_prefix_environment(layout_.prefix(), plan.environment, error))
                             return false;
                         // A prepare step that names no done files counts as
                         // finished once it has run (docs/DEVELOPERS.md).
                         Manifest manifest;
                         const bool no_done = read_manifest(installed.folder, &manifest) && manifest.prepare.done.empty();
                         if (step == PlayStep::prepare && no_done && !mark_prepared(installed, error))
                             return false;
                         std::lock_guard<std::mutex> lock(mutex_);
                         play_ready_ = plan.profile.id;
                         *error = step == PlayStep::prepare ? "Setting " + installed.name + " up first. Press Play again when it's back."
                                                            : "Starting " + installed.name + ".";
                         return true;
                     });
}

bool Service::take_play(std::string *profile_id)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (play_ready_.empty())
        return false;
    *profile_id = play_ready_;
    play_ready_.clear();
    return true;
}

bool Service::remove(const Installed &installed)
{
    return start_job(JobState::Kind::remove, installed.id,
                     [installed](std::string *error)
                     {
                         if (!rl::remove(installed, error))
                             return false;
                         *error = installed.name + " was removed.";
                         return true;
                     });
}

void Service::cancel_job()
{
    cancel_ = true;
}

JobState Service::job() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return job_;
}

// ---- pictures ----

void Service::want_picture(const std::string &url, int width, int height)
{
    if (url.empty())
        return;
    std::lock_guard<std::mutex> lock(mutex_);
    const auto same = [&](const PictureRequest &request) { return request.url == url; };
    const auto found = std::find_if(picture_requests_.begin(), picture_requests_.end(), same);
    if (found != picture_requests_.end())
        picture_requests_.erase(found);
    picture_requests_.push_front({url, width, height});
    // What scrolled out of view long ago isn't worth fetching any more.
    while (picture_requests_.size() > kMaxPictureRequests)
        picture_requests_.pop_back();
    pictures_wake_.notify_one();
}

bool Service::take_picture(std::string *url, art::Image *image)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (pictures_ready_.empty())
        return false;
    *url = std::move(pictures_ready_.front().first);
    *image = std::move(pictures_ready_.front().second);
    pictures_ready_.pop_front();
    pictures_wake_.notify_one();
    return true;
}

} // namespace rl
