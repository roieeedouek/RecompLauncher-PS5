// RecompLauncher for PS5 - The screens: the catalog, a game's page, Easy Setup.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rl/app.hpp"

#include "rl/files.hpp"
#include "rl/play.hpp"
#include "ui/glyphs.hpp"
#include "ui/widgets.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace rl
{

using hui::Action;
using hui::Direction;
using hui::InputFrame;
using hui::gfx::Align;
using hui::gfx::Color;
using hui::gfx::Rect;
namespace ui = hui::ui;

namespace
{

// recomplauncher.com's teal.
constexpr std::uint32_t kTeal = 0x34f2e8;
constexpr int kCoverWidth = 240;
constexpr int kCoverHeight = 360;
constexpr int kHeroWidth = 1920;
constexpr int kHeroHeight = 620;
// Textures kept before the least recently drawn are let go: a cover is
// 240 x 360 x 4 bytes, so this is about 40 MB at most.
constexpr std::size_t kMaxPictures = 110;
// Decoded pictures turned into textures per frame: uploads cost frame time.
constexpr int kUploadsPerFrame = 4;

ui::Theme make_theme()
{
    ui::Theme theme = ui::themes()[0];
    for (const ui::Theme &candidate : ui::themes())
    {
        if (std::string_view(candidate.id) == "acrylic")
            theme = candidate;
    }
    theme.backdrop.mode = hui::gfx::BackdropMode::aurora;
    theme.backdrop.colors[0] = Color::rgb(0x061417);
    theme.backdrop.colors[1] = Color::rgb(0x0b1f2a);
    theme.backdrop.colors[2] = Color::rgb(0x0f6f78);
    theme.backdrop.colors[3] = Color::rgb(0x2a3f9e);
    theme.page = Color::rgb(0x0a171c);
    theme.primary = Color::rgb(kTeal);
    theme.on_primary = Color::rgb(0x03282a);
    theme.accent = Color::rgb(kTeal);
    return theme;
}

std::string megabytes(std::int64_t bytes)
{
    char text[32];
    std::snprintf(text, sizeof(text), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    return text;
}

const char *stage_text(Progress::Stage stage)
{
    switch (stage)
    {
    case Progress::Stage::release:
        return "Finding the release";
    case Progress::Stage::download:
        return "Downloading";
    case Progress::Stage::verify:
        return "Checking the download";
    case Progress::Stage::unpack:
        return "Unpacking";
    case Progress::Stage::finish:
        return "Finishing";
    }
    return "";
}

// A colour for a game without a cover yet, the same for it every time.
Color placeholder_color(std::string_view id)
{
    std::uint32_t hash = 2166136261u;
    for (const char c : id)
        hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
    static const std::uint32_t colors[] = {0x12343c, 0x1d2b4f, 0x2b1d4f, 0x3c2412, 0x123c26, 0x3c1230};
    return Color::rgb(colors[hash % 6]);
}

// The drives a game file can come from, as the console mounts them.
std::vector<std::string> drive_roots()
{
    std::vector<std::string> out;
    for (const char *drive : {"/mnt/usb0", "/mnt/usb1", "/mnt/usb2", "/mnt/usb3", "/mnt/usb4", "/mnt/usb5",
                              "/mnt/usb6", "/mnt/usb7", "/mnt/ext0", "/mnt/ext1"})
    {
        if (files::is_dir(drive))
            out.emplace_back(drive);
    }
    out.emplace_back("/data");
    return out;
}

// settings_rows_ entries that aren't a setting.
constexpr int kHeaderRow = -1;
constexpr int kAdvancedRow = -2;

ui::ListItem row(std::string title)
{
    ui::ListItem item;
    item.title = std::move(title);
    return item;
}

} // namespace

App::App(const ui::Fonts &fonts, Service &service, Textures textures, std::string version)
    : fonts_(fonts), service_(service), textures_(std::move(textures)), version_(std::move(version)),
      theme_(make_theme())
{
    tabs_.style.theme = theme_;
    tabs_.style.kind = ui::TabKind::pill;
    tabs_.set_bounds({80, 136, 1100, 60});

    grid_.style.theme = theme_;
    grid_.style.columns = 7;
    grid_.style.gap_x = 26.0f;
    grid_.style.gap_y = 30.0f;
    grid_.style.card.art_aspect = 2.0f / 3.0f;
    grid_.style.card.focus_scale = 1.07f;
    grid_.style.card.glow = true;
    grid_.set_bounds({70, 220, 1780, 770});
    grid_.content = [this](ui::Canvas &canvas, const Rect &cell, const ui::CardItem &, int index, float focus)
    { draw_cell(canvas, cell, index, focus); };

    action_list_.style.theme = theme_;
    action_list_.style.cards = true;
    action_list_.style.row_height = 72.0f;
    action_list_.set_bounds({1240, 560, 600, 420});

    files_list_.style.theme = theme_;
    files_list_.style.panel = true;
    files_list_.style.row_height = 64.0f;
    files_list_.set_bounds({360, 220, 1200, 700});

    program_list_.style.theme = theme_;
    program_list_.style.panel = true;
    program_list_.style.row_height = 64.0f;
    program_list_.set_bounds({460, 220, 1000, 700});

    settings_list_.style.theme = theme_;
    settings_list_.style.panel = true;
    settings_list_.set_bounds({360, 220, 1200, 760});

    menu_list_.style.theme = theme_;
    menu_list_.style.panel = true;
    menu_list_.set_bounds({660, 380, 600, 260});

    keyboard_.style.theme = theme_;
    keyboard_.set_bounds({360, 600, 1200, 400});
    keyboard_.on_text = [this](std::string_view text)
    {
        *typing_ += std::string(text);
        if (typing_ == &query_)
            rebuild_view();
    };
    keyboard_.on_backspace = [this]
    {
        std::string &text = *typing_;
        if (text.empty())
            return;
        // Back over one whole UTF-8 character.
        std::size_t cut = text.size() - 1;
        while (cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
            --cut;
        text.erase(cut);
        if (typing_ == &query_)
            rebuild_view();
    };

    dialog_.style.theme = theme_;
    dialog_.set_bounds({0, 0, 1920, 1080});
    toasts_.style.theme = theme_;
    toasts_.set_bounds({0, 0, 1920, 1080});

    service_.refresh_catalog(false);
    service_.rescan();
    rebuild_view();
}

App::~App()
{
    for (auto &entry : pictures_)
    {
        if (entry.second.texture != 0 && textures_.destroy)
            textures_.destroy(entry.second.texture);
    }
}

Color App::accent() const
{
    return Color::rgb(kTeal);
}

bool App::open_by_id(const std::string &id)
{
    const Game *game = catalog_ != nullptr ? catalog_->find(id) : nullptr;
    if (game == nullptr)
        return false;
    open_game(*game);
    return true;
}

bool App::install_by_id(const std::string &id)
{
    if (!open_by_id(id))
        return false;
    run_action(GameAction::install);
    return true;
}

bool App::play_by_id(const std::string &id)
{
    if (!open_by_id(id) || installed_copy(id) == nullptr)
        return false;
    run_action(GameAction::play);
    return true;
}

bool App::game_file_by_id(const std::string &id, const std::string &path)
{
    if (!open_by_id(id) || installed_copy(id) == nullptr)
        return false;
    files_input_.clear();
    pick_game_file(path);
    return true;
}

bool App::program_by_id(const std::string &id, const std::string &program)
{
    const Installed *copy = installed_copy(id);
    if (copy == nullptr)
        return false;
    return service_.set_program_choice(*copy, program);
}

bool App::options_by_id(const std::string &id, const std::string &text)
{
    const Installed *copy = installed_copy(id);
    return copy != nullptr && service_.set_launch_options(*copy, text);
}

bool App::pad_pointer_by_id(const std::string &id, bool on)
{
    const Installed *copy = installed_copy(id);
    return copy != nullptr && service_.set_pad_pointer(*copy, on);
}

bool App::setting_by_id(const std::string &id, const std::string &setting_id, int choice)
{
    const Installed *copy = installed_copy(id);
    return copy != nullptr && service_.set_setting(*copy, setting_id, choice);
}

bool App::share_cpu_by_id(const std::string &id, bool on)
{
    const Installed *copy = installed_copy(id);
    return copy != nullptr && service_.set_share_cpu(*copy, on);
}

bool App::take_play_request(std::string *profile_id)
{
    if (play_profile_.empty())
        return false;
    *profile_id = play_profile_;
    play_profile_.clear();
    return true;
}

// ---- data ----

void App::sync_service()
{
    catalog_state_ = service_.catalog();
    if (catalog_state_.revision != catalog_revision_)
    {
        const bool first = catalog_ == nullptr && catalog_state_.catalog != nullptr;
        catalog_revision_ = catalog_state_.revision;
        if (catalog_state_.catalog != nullptr)
            catalog_ = catalog_state_.catalog;
        // The game page holds a pointer into the old list: find it again.
        if (catalog_ != nullptr && !open_game_id_.empty())
            open_game_ = catalog_->find(open_game_id_);
        rebuild_view();
        if (first)
            grid_.enter();
        if (!catalog_state_.error.empty() && !catalog_state_.loading)
            toasts_.push(ui::StatusKind::warning, catalog_state_.offline ? "Offline" : "Catalog",
                         catalog_state_.error);
    }
    const std::uint64_t revision = service_.installed_revision();
    if (revision != installed_revision_)
    {
        installed_revision_ = revision;
        installed_ = service_.installed();
        if (tab_ == Tab::installed)
            rebuild_view();
        if (overlay_ == Overlay::game)
            rebuild_actions();
        if (overlay_ == Overlay::settings)
            rebuild_settings();
    }
    std::string ready;
    if (service_.take_play(&ready))
        play_profile_ = ready;
    const bool was_running = job_.running;
    job_ = service_.job();
    // A job that just started shows Stop in place of the actions it blocks.
    if (job_.running != was_running && overlay_ == Overlay::game)
        rebuild_actions();
    if (job_.serial != job_serial_)
    {
        job_serial_ = job_.serial;
        const char *title = job_.ok ? "Done" : "Didn't finish";
        toasts_.push(job_.ok ? ui::StatusKind::success : ui::StatusKind::danger, title, job_.message, 7.0f);
        feedback_.play(job_.ok ? hui::audio::Cue::complete : hui::audio::Cue::error);
        if (overlay_ == Overlay::game)
            rebuild_actions();
        // A setting just saved: show what its file says now.
        if (overlay_ == Overlay::settings)
            rebuild_settings();
    }
}

void App::rebuild_view()
{
    view_.clear();
    if (catalog_ == nullptr)
    {
        grid_.set_count(0);
        tabs_.set_tabs({{"All recomps"}, {"Installed"}, {"Search"}});
        return;
    }
    const std::vector<Game> &games = catalog_->games;
    for (int i = 0; i < static_cast<int>(games.size()); ++i)
    {
        const Game &game = games[static_cast<std::size_t>(i)];
        if (tab_ == Tab::installed && find_installed(installed_, game.id) == nullptr)
            continue;
        if (tab_ == Tab::search)
        {
            const bool match = contains_folded(game.name, query_) || contains_folded(game.game, query_) ||
                               contains_folded(catalog_->origin_name(game.origin), query_);
            if (!match)
                continue;
        }
        view_.push_back(i);
    }
    int installed_count = 0;
    for (const Game &game : games)
        installed_count += find_installed(installed_, game.id) != nullptr ? 1 : 0;
    const std::string search = query_.empty() ? std::string("Search") : "\xE2\x80\x9C" + query_ + "\xE2\x80\x9D";
    tabs_.set_tabs({{"All recomps", static_cast<int>(games.size())}, {"Installed", installed_count}, {search}});
    tabs_.set_active(static_cast<int>(tab_), true);
    grid_.set_count(static_cast<int>(view_.size()));
}

const Game *App::game_at(int index) const
{
    if (catalog_ == nullptr || index < 0 || index >= static_cast<int>(view_.size()))
        return nullptr;
    return &catalog_->games[static_cast<std::size_t>(view_[static_cast<std::size_t>(index)])];
}

const Installed *App::installed_copy(const std::string &id) const
{
    return find_installed(installed_, id);
}

std::string App::root_label(const std::string &root) const
{
    if (root == "/data/playden-import")
        return "Console storage";
    if (root.compare(0, 8, "/mnt/usb") == 0)
        return "USB drive " + root.substr(8, 1);
    if (root.compare(0, 8, "/mnt/ext") == 0)
        return "Extended storage " + root.substr(8, 1);
    return root;
}

// ---- pictures ----

const App::Picture *App::picture(const std::string &url, int width, int height)
{
    if (url.empty())
        return nullptr;
    Picture &entry = pictures_[url];
    entry.used = frame_;
    if (!entry.asked)
    {
        entry.asked = true;
        service_.want_picture(url, width, height);
    }
    if (entry.texture == 0)
        return nullptr;
    return &entry;
}

void App::receive_pictures()
{
    std::string url;
    art::Image image;
    for (int i = 0; i < kUploadsPerFrame && service_.take_picture(&url, &image); ++i)
    {
        auto found = pictures_.find(url);
        if (found == pictures_.end())
            continue;
        if (image.empty() || !textures_.create)
        {
            found->second.failed = true;
            continue;
        }
        if (found->second.texture != 0 && textures_.destroy)
            textures_.destroy(found->second.texture);
        found->second.texture = textures_.create(image.width, image.height, image.rgba.data());
        found->second.width = image.width;
        found->second.height = image.height;
    }
    if (pictures_.size() <= kMaxPictures)
        return;
    // Let go of the pictures drawn longest ago; they are asked for again
    // (from the disk cache) when they come back into view.
    std::vector<std::pair<std::uint64_t, std::string>> by_age;
    for (const auto &entry : pictures_)
        by_age.emplace_back(entry.second.used, entry.first);
    std::sort(by_age.begin(), by_age.end());
    const std::size_t extra = pictures_.size() - kMaxPictures;
    for (std::size_t i = 0; i < extra; ++i)
    {
        auto found = pictures_.find(by_age[i].second);
        if (found->second.used == frame_)
            break;
        if (found->second.texture != 0 && textures_.destroy)
            textures_.destroy(found->second.texture);
        pictures_.erase(found);
    }
}

// ---- input ----

void App::update(const InputFrame &input, float dt)
{
    feedback_.clear();
    time_ += dt;
    ++frame_;
    sync_service();
    receive_pictures();

    switch (overlay_)
    {
    case Overlay::none:
        update_home(input);
        break;
    case Overlay::game:
        update_game(input);
        break;
    case Overlay::search:
        update_search(input);
        break;
    case Overlay::files:
        update_files(input);
        break;
    case Overlay::confirm_remove:
        update_confirm(input);
        break;
    case Overlay::menu:
        update_menu(input);
        break;
    case Overlay::options:
        update_options(input);
        break;
    case Overlay::program:
        update_program(input);
        break;
    case Overlay::settings:
        update_settings(input);
        break;
    }
    tabs_.update(dt);
    grid_.update(dt);
    action_list_.update(dt);
    files_list_.update(dt);
    menu_list_.update(dt);
    settings_list_.update(dt);
    keyboard_.update(dt);
    dialog_.update(dt);
    toasts_.update(dt, feedback_);
}

void App::update_home(const InputFrame &input)
{
    if (input.is_pressed(Action::page_prev) || input.is_pressed(Action::page_next))
    {
        const int direction = input.is_pressed(Action::page_next) ? 1 : -1;
        if (tabs_.step(direction, input, feedback_) == ui::Event::changed)
        {
            tab_ = static_cast<Tab>(tabs_.active());
            rebuild_view();
            grid_.set_focus(0, true);
            grid_.enter();
        }
        return;
    }
    if (input.is_pressed(Action::north))
    {
        overlay_ = Overlay::search;
        tab_ = Tab::search;
        rebuild_view();
        keyboard_.enter();
        feedback_.play(hui::audio::Cue::modal_open);
        return;
    }
    if (input.is_pressed(Action::west))
    {
        service_.refresh_catalog(true);
        service_.rescan();
        toasts_.push(ui::StatusKind::info, "Refreshing", "Reading the list from recomplauncher.com.", 3.0f);
        return;
    }
    if (input.is_pressed(Action::menu))
    {
        overlay_ = Overlay::menu;
        menu_list_.set_items({row("Refresh the list"), row("Look for drives again"), row("Close RecompLauncher")});
        menu_list_.set_focus(0, true);
        menu_list_.enter();
        feedback_.play(hui::audio::Cue::modal_open);
        return;
    }
    if (grid_.handle(input, feedback_) != ui::Event::activated)
        return;
    const Game *game = game_at(grid_.focus());
    if (game != nullptr)
        open_game(*game);
}

void App::open_game(const Game &game)
{
    open_game_ = &game;
    open_game_id_ = game.id;
    overlay_ = Overlay::game;
    rebuild_actions();
    action_list_.set_focus(0, true);
    action_list_.enter();
    feedback_.play(hui::audio::Cue::modal_open);
}

void App::rebuild_actions()
{
    actions_.clear();
    action_inputs_.clear();
    if (open_game_ == nullptr)
        return;
    const Installed *copy = installed_copy(open_game_->id);
    std::vector<ui::ListItem> items;
    const auto add = [&](GameAction action, ui::ListItem item, const std::string &input = std::string())
    {
        actions_.push_back(action);
        action_inputs_.push_back(input);
        item.tag = static_cast<int>(action);
        items.push_back(std::move(item));
    };
    const bool busy = job_.running;
    const bool this_one = busy && job_.game_id == open_game_->id;
    if (this_one)
    {
        add(GameAction::cancel, row("Stop"));
        action_list_.set_items(std::move(items));
        return;
    }
    if (copy == nullptr)
    {
        ui::ListItem install = row("Install");
        install.value = open_game_->size;
        install.disabled = busy;
        add(GameAction::install, install);
        action_list_.set_items(std::move(items));
        return;
    }
    ui::ListItem play = row("Play");
    play.disabled = busy;
    add(GameAction::play, play);
    if (!setup_program(*copy, *open_game_).empty())
    {
        ui::ListItem setup = row("Run its setup");
        setup.value = files::base_name(open_game_->boot_setup);
        setup.disabled = busy;
        add(GameAction::setup, setup);
    }
    const std::string &how = open_game_->files_how;
    Manifest manifest;
    const bool release_inputs = read_manifest(copy->folder, &manifest) && !manifest.inputs.empty();
    // A release names each file it needs (its inputs): one row for each.
    for (const ManifestInput &input : release_inputs ? manifest.inputs : std::vector<ManifestInput>())
    {
        const std::string picked = input_path(*copy, input.id);
        ui::ListItem file = row(input.label.empty() ? input.id : input.label);
        file.value = !picked.empty() ? files::base_name(picked) : input.optional ? "Optional" : "Needed";
        file.chevron = true;
        file.disabled = busy;
        add(GameAction::game_file, file, input.id);
    }
    if (!release_inputs && (how == "folder" || how == "flag" || how == "env"))
    {
        ui::ListItem file = row("Your game file");
        file.value = needs_game_file(*copy, *open_game_) ? "Needed"
                     : copy->game_path.empty()          ? files::base_name(copy->game_files.back())
                                                        : files::base_name(copy->game_path);
        file.chevron = true;
        file.disabled = busy;
        add(GameAction::game_file, file);
    }
    const std::vector<SettingState> states = game_settings(*copy, &manifest);
    const auto editable = std::count_if(states.begin(), states.end(), [](const SettingState &state) { return state.editable; });
    if (editable > 0)
    {
        ui::ListItem settings = row("Settings");
        settings.subtitle = "The game's own options, from its release";
        settings.value = std::to_string(editable);
        settings.chevron = true;
        settings.disabled = busy;
        add(GameAction::settings, settings);
    }
    ui::ListItem program = row("Program");
    program.value = copy->program_choice.empty() ? "As the release says" : files::base_name(copy->program_choice);
    program.chevron = true;
    program.disabled = busy;
    add(GameAction::program, program);
    ui::ListItem share = row("Share the CPU");
    share.subtitle = "For a game that freezes the console: its threads take turns";
    share.value = copy->share_cpu ? "On" : "Off";
    share.disabled = busy;
    add(GameAction::share_cpu, share);
    ui::ListItem pointer = row("Pad as mouse");
    pointer.subtitle = "For a Windows dialog: right stick moves the pointer, touchpad click clicks";
    pointer.value = copy->pad_pointer ? "On" : "Off";
    pointer.disabled = busy;
    add(GameAction::pad_pointer, pointer);
    ui::ListItem options = row("Launch options");
    options.value = copy->launch_options.empty() ? "None" : copy->launch_options;
    options.chevron = true;
    options.disabled = busy;
    add(GameAction::options, options);
    const bool newer = !open_game_->version.empty() && copy->version != open_game_->version;
    ui::ListItem install = row(newer ? "Update to " + open_game_->version : "Reinstall");
    install.value = copy->version.empty() ? std::string() : "v" + copy->version;
    install.badge = newer ? "NEW" : "";
    install.disabled = busy;
    add(GameAction::install, install);
    ui::ListItem remove = row("Remove");
    remove.disabled = busy;
    add(GameAction::remove, remove);
    action_list_.set_items(std::move(items));
}

void App::run_action(GameAction action)
{
    if (open_game_ == nullptr)
        return;
    const Installed *copy = installed_copy(open_game_->id);
    switch (action)
    {
    case GameAction::play:
        if (copy != nullptr && !service_.play(*copy, *open_game_))
            toasts_.push(ui::StatusKind::warning, "Busy", "Wait for the job that is running.");
        break;
    case GameAction::setup:
        if (copy != nullptr && !service_.play(*copy, *open_game_, true))
            toasts_.push(ui::StatusKind::warning, "Busy", "Wait for the job that is running.");
        break;
    case GameAction::install:
        if (!service_.install(*open_game_))
            toasts_.push(ui::StatusKind::warning, "Busy", "Another install is running. It goes on after.");
        break;
    case GameAction::program:
    {
        if (copy == nullptr)
            break;
        overlay_ = Overlay::program;
        program_paths_ = {std::string()};
        std::vector<ui::ListItem> items = {row("As the release says")};
        for (const std::string &path : programs_in(copy->folder))
        {
            ui::ListItem item = row(files::base_name(path));
            item.subtitle = path;
            items.push_back(item);
            program_paths_.push_back(path);
        }
        program_list_.set_items(std::move(items));
        program_list_.set_focus(0, true);
        program_list_.enter();
        feedback_.play(hui::audio::Cue::modal_open);
        return;
    }
    case GameAction::settings:
        open_settings();
        return;
    case GameAction::share_cpu:
        if (copy != nullptr && !service_.set_share_cpu(*copy, !copy->share_cpu))
            toasts_.push(ui::StatusKind::warning, "Busy", "Wait for the job that is running.");
        break;
    case GameAction::pad_pointer:
        if (copy != nullptr && !service_.set_pad_pointer(*copy, !copy->pad_pointer))
            toasts_.push(ui::StatusKind::warning, "Busy", "Wait for the job that is running.");
        break;
    case GameAction::options:
        overlay_ = Overlay::options;
        options_text_ = copy != nullptr ? copy->launch_options : std::string();
        typing_ = &options_text_;
        keyboard_.enter();
        feedback_.play(hui::audio::Cue::modal_open);
        return;
    case GameAction::game_file:
    {
        const std::vector<std::string> drives = drive_roots();
        open_files(drives.size() > 1 ? std::string() : drives.front());
        return;
    }
    case GameAction::remove:
    {
        overlay_ = Overlay::confirm_remove;
        ui::DialogContent content;
        content.icon = ui::StatusKind::warning;
        content.title = "Remove " + open_game_->name + "?";
        content.body = "Its folder is deleted from " + (copy != nullptr ? copy->folder : std::string()) +
                       ", with the game files you added and the saves it keeps there.";
        ui::DialogButton remove_button{"Remove", ui::ButtonKind::primary, true};
        content.buttons = {{"Keep it"}, remove_button};
        dialog_.open(content, feedback_);
        return;
    }
    case GameAction::cancel:
        service_.cancel_job();
        break;
    }
    rebuild_actions();
}

void App::update_game(const InputFrame &input)
{
    const ui::Event event = action_list_.handle(input, feedback_);
    if (event == ui::Event::cancelled)
    {
        overlay_ = Overlay::none;
        open_game_ = nullptr;
        open_game_id_.clear();
        return;
    }
    if (event != ui::Event::activated)
        return;
    const int focus = action_list_.focus();
    if (focus < 0 || focus >= static_cast<int>(actions_.size()))
        return;
    const std::size_t index = static_cast<std::size_t>(focus);
    files_input_ = action_inputs_[index];
    files_input_label_ = files_input_.empty() ? std::string() : action_list_.items()[index].title;
    run_action(actions_[index]);
}

void App::update_search(const InputFrame &input)
{
    const ui::Event event = keyboard_.handle(input, feedback_);
    if (event == ui::Event::activated || event == ui::Event::cancelled || input.is_pressed(Action::north))
    {
        overlay_ = Overlay::none;
        if (query_.empty())
            tab_ = Tab::all;
        rebuild_view();
        grid_.set_focus(0, true);
        feedback_.play(hui::audio::Cue::modal_close);
    }
}

void App::open_files(std::string folder)
{
    overlay_ = Overlay::files;
    files_folder_ = folder;
    files_paths_.clear();
    files_dirs_.clear();
    std::vector<ui::ListItem> items;
    if (folder.empty())
    {
        for (const std::string &drive : drive_roots())
        {
            ui::ListItem item = row(drive == "/data" ? "Console storage (/data)" : root_label(drive) + " (" + drive + ")");
            item.chevron = true;
            items.push_back(item);
            files_paths_.push_back(drive);
            files_dirs_.push_back(true);
        }
    }
    else
    {
        int error = 0;
        std::vector<files::Entry> entries = files::list(folder, &error);
        // In the log too, for a folder the console shows but the app can't read.
        std::printf("[RL] files folder=%s entries=%zu error=%d\n", folder.c_str(), entries.size(), error);
        std::sort(entries.begin(), entries.end(), [](const files::Entry &a, const files::Entry &b)
                  { return a.dir != b.dir ? a.dir : lower(a.name) < lower(b.name); });
        for (const files::Entry &entry : entries)
        {
            if (entry.name.empty() || entry.name[0] == '.')
                continue;
            const std::string path = files::join(folder, entry.name);
            ui::ListItem item = row(entry.name);
            item.chevron = entry.dir;
            if (!entry.dir)
                item.value = megabytes(files::size_of(path));
            items.push_back(item);
            files_paths_.push_back(path);
            files_dirs_.push_back(entry.dir);
        }
        if (items.empty())
        {
            const std::string why = "Can't read this folder: " + std::string(std::strerror(error));
            ui::ListItem none = row(error != 0 ? why : std::string("Nothing here"));
            none.disabled = true;
            items.push_back(none);
            files_paths_.emplace_back();
            files_dirs_.push_back(false);
        }
    }
    files_list_.set_items(std::move(items));
    files_list_.set_focus(0, true);
    files_list_.enter();
}

void App::pick_game_file(const std::string &path)
{
    const Installed *copy = open_game_ != nullptr ? installed_copy(open_game_->id) : nullptr;
    overlay_ = Overlay::game;
    if (copy == nullptr)
        return;
    const bool saved = files_input_.empty() ? service_.set_game_file(*copy, *open_game_, path)
                                            : service_.set_input_path(*copy, files_input_, path);
    if (!saved)
        toasts_.push(ui::StatusKind::warning, "Busy", "Wait for the job that is running.");
    rebuild_actions();
}

void App::update_files(const InputFrame &input)
{
    // Square takes the folder being shown, for a recomp that reads its game
    // from a folder (an extracted disc).
    if (input.is_pressed(Action::west) && !files_folder_.empty())
    {
        pick_game_file(files_folder_);
        return;
    }
    const ui::Event event = files_list_.handle(input, feedback_);
    if (event == ui::Event::cancelled)
    {
        const std::vector<std::string> drives = drive_roots();
        const bool at_drive = std::find(drives.begin(), drives.end(), files_folder_) != drives.end();
        if (files_folder_.empty() || (at_drive && drives.size() == 1))
        {
            overlay_ = Overlay::game;
            return;
        }
        open_files(at_drive ? std::string() : files::parent(files_folder_));
        return;
    }
    if (event != ui::Event::activated)
        return;
    const std::size_t focus = static_cast<std::size_t>(files_list_.focus());
    if (focus >= files_paths_.size() || files_paths_[focus].empty())
        return;
    if (files_dirs_[focus])
    {
        open_files(files_paths_[focus]);
        return;
    }
    pick_game_file(files_paths_[focus]);
}

void App::update_program(const InputFrame &input)
{
    const ui::Event event = program_list_.handle(input, feedback_);
    if (event == ui::Event::cancelled)
    {
        overlay_ = Overlay::game;
        return;
    }
    if (event != ui::Event::activated)
        return;
    const std::size_t focus = static_cast<std::size_t>(program_list_.focus());
    const Installed *copy = open_game_ != nullptr ? installed_copy(open_game_->id) : nullptr;
    overlay_ = Overlay::game;
    if (copy == nullptr || focus >= program_paths_.size())
        return;
    if (!service_.set_program_choice(*copy, program_paths_[focus]))
        toasts_.push(ui::StatusKind::warning, "Busy", "Wait for the job that is running.");
}

void App::open_settings()
{
    overlay_ = Overlay::settings;
    rebuild_settings();
    settings_list_.set_focus(0, true);
    settings_list_.enter();
    feedback_.play(hui::audio::Cue::modal_open);
}

// The rows: a setting per row, with a heading where its group changes, and
// Show Advanced Options at the end when some are hidden behind it.
void App::rebuild_settings()
{
    settings_rows_.clear();
    settings_states_.clear();
    const Installed *copy = open_game_ != nullptr ? installed_copy(open_game_->id) : nullptr;
    if (copy == nullptr)
        return;
    settings_states_ = game_settings(*copy, &settings_manifest_);
    std::vector<ui::ListItem> items;
    std::string group;
    bool any_advanced = false;
    for (std::size_t i = 0; i < settings_states_.size(); ++i)
    {
        const ManifestSetting &setting = settings_manifest_.settings[i];
        const SettingState &state = settings_states_[i];
        if (!state.editable)
            continue;
        any_advanced = any_advanced || setting.advanced;
        if (setting.advanced && !show_advanced_)
            continue;
        if (!setting.group.empty() && setting.group != group)
        {
            ui::ListItem heading;
            heading.title = setting.group;
            heading.header = true;
            items.push_back(heading);
            settings_rows_.push_back(kHeaderRow);
        }
        group = setting.group;
        ui::ListItem item = row(setting.label);
        item.subtitle = setting.help;
        item.value = setting.choices[static_cast<std::size_t>(state.choice)].label;
        item.disabled = !state.applies;
        items.push_back(item);
        settings_rows_.push_back(static_cast<int>(i));
    }
    if (any_advanced)
    {
        items.push_back(row(show_advanced_ ? "Hide advanced options" : "Show advanced options"));
        settings_rows_.push_back(kAdvancedRow);
    }
    const int focus = settings_list_.focus();
    const int last = static_cast<int>(settings_rows_.size()) - 1;
    settings_list_.set_items(std::move(items));
    settings_list_.set_focus(focus > last ? last : focus, true);
}

void App::step_setting(int index, int direction)
{
    const Installed *copy = open_game_ != nullptr ? installed_copy(open_game_->id) : nullptr;
    const int focus = settings_list_.focus();
    const bool greyed = settings_list_.items()[static_cast<std::size_t>(focus)].disabled;
    if (copy == nullptr || greyed || job_.running)
    {
        feedback_.play(hui::audio::Cue::error);
        return;
    }
    const ManifestSetting &setting = settings_manifest_.settings[static_cast<std::size_t>(index)];
    const int count = static_cast<int>(setting.choices.size());
    const int next = (settings_states_[static_cast<std::size_t>(index)].choice + direction + count) % count;
    if (!service_.set_setting(*copy, setting.id, next))
    {
        feedback_.play(hui::audio::Cue::error);
        return;
    }
    // Shown at once; the row is read again from the file when the job ends.
    settings_states_[static_cast<std::size_t>(index)].choice = next;
    settings_list_.item(focus).value = setting.choices[static_cast<std::size_t>(next)].label;
    feedback_.play(hui::audio::Cue::toggle);
}

void App::update_settings(const InputFrame &input)
{
    const int focus = settings_list_.focus();
    const bool on_row = focus >= 0 && focus < static_cast<int>(settings_rows_.size());
    const int row_kind = on_row ? settings_rows_[static_cast<std::size_t>(focus)] : kHeaderRow;
    const bool sideways = input.nav == Direction::left || input.nav == Direction::right;
    if (sideways && row_kind >= 0)
    {
        step_setting(row_kind, input.nav == Direction::right ? 1 : -1);
        return;
    }
    const ui::Event event = settings_list_.handle(input, feedback_);
    if (event == ui::Event::cancelled)
    {
        overlay_ = Overlay::game;
        rebuild_actions();
        return;
    }
    if (event != ui::Event::activated)
        return;
    if (row_kind == kAdvancedRow)
    {
        show_advanced_ = !show_advanced_;
        rebuild_settings();
        return;
    }
    if (row_kind >= 0)
        step_setting(row_kind, 1);
}

void App::update_options(const InputFrame &input)
{
    const ui::Event event = keyboard_.handle(input, feedback_);
    if (event != ui::Event::activated && event != ui::Event::cancelled)
        return;
    typing_ = &query_;
    overlay_ = Overlay::game;
    feedback_.play(hui::audio::Cue::modal_close);
    const Installed *copy = open_game_ != nullptr ? installed_copy(open_game_->id) : nullptr;
    if (event != ui::Event::activated || copy == nullptr)
        return;
    // Checked here so a mistake shows while the text is in front of the player.
    LaunchOptions parsed;
    std::string error;
    if (!parse_launch_options(options_text_, &parsed, &error))
    {
        toasts_.push(ui::StatusKind::danger, "Launch options", error, 7.0f);
        return;
    }
    if (!service_.set_launch_options(*copy, options_text_))
        toasts_.push(ui::StatusKind::warning, "Busy", "Wait for the job that is running.");
}

void App::update_confirm(const InputFrame &input)
{
    const ui::Event event = dialog_.handle(input, feedback_);
    if (event != ui::Event::activated && event != ui::Event::cancelled)
        return;
    const bool remove = event == ui::Event::activated && dialog_.choice() == 1;
    dialog_.close(feedback_);
    overlay_ = Overlay::game;
    const Installed *copy = open_game_ != nullptr ? installed_copy(open_game_->id) : nullptr;
    if (remove && copy != nullptr)
        service_.remove(*copy);
    rebuild_actions();
}

void App::update_menu(const InputFrame &input)
{
    const ui::Event event = menu_list_.handle(input, feedback_);
    if (event == ui::Event::cancelled || input.is_pressed(Action::menu))
    {
        overlay_ = Overlay::none;
        feedback_.play(hui::audio::Cue::modal_close);
        return;
    }
    if (event != ui::Event::activated)
        return;
    overlay_ = Overlay::none;
    switch (menu_list_.focus())
    {
    case 0:
        service_.refresh_catalog(true);
        break;
    case 1:
        service_.rescan();
        break;
    default:
        quit_ = true;
        break;
    }
}

// ---- drawing ----

void App::draw(Frame &frame)
{
    frame.backdrop = theme_.backdrop;
    frame.backdrop.time = time_;
    frame.scene.clear();
    frame.overlay.clear();
    frame.glass = overlay_ != Overlay::none;
    ui::Canvas scene{frame.scene, fonts_, 0, time_};
    draw_home(frame, scene);
    ui::Canvas over{frame.overlay, fonts_, frame.glass_texture, time_};
    const bool over_game = overlay_ == Overlay::game || overlay_ == Overlay::files ||
                           overlay_ == Overlay::confirm_remove || overlay_ == Overlay::options ||
                           overlay_ == Overlay::program || overlay_ == Overlay::settings;
    if (over_game)
        draw_game(frame, over);
    if (overlay_ == Overlay::files)
        draw_files(over);
    if (overlay_ == Overlay::search)
        draw_search(over);
    if (overlay_ == Overlay::options)
        draw_options(over);
    if (overlay_ == Overlay::program)
    {
        frame.overlay.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 0.55f));
        ui::Painter paint(frame.overlay, fonts_, theme_, frame.glass_texture);
        paint.heading("Which program Play starts", 460, 170, 36);
        program_list_.draw(over);
    }
    if (overlay_ == Overlay::settings)
        draw_settings(over);
    if (overlay_ == Overlay::menu)
    {
        ui::Painter paint(frame.overlay, fonts_, theme_, frame.glass_texture);
        frame.overlay.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 0.45f));
        paint.heading("RecompLauncher", 960, 350, 40, Align::center);
        menu_list_.draw(over);
    }
    if (overlay_ == Overlay::confirm_remove)
        dialog_.draw(over);
    toasts_.draw(over);
}

void App::draw_hints(hui::gfx::DrawList &list, const ui::Hint *hints, int count)
{
    ui::HintLayout layout;
    layout.cy = 1036.0f;
    layout.size = 34.0f;
    layout.text_size = 22.0f;
    ui::draw_hints(list, fonts_, ui::GlyphStyle::dark(), hints, count, 1840.0f, true, layout);
}

void App::draw_home(Frame &frame, ui::Canvas &canvas)
{
    ui::Painter paint(frame.scene, fonts_, theme_);
    const Color muted = theme_.text_muted;
    const float title = paint.heading("RecompLauncher", 80, 96, 50);
    paint.body("for PS5", 80 + title + 16, 96, 26, Color::rgb(kTeal));
    std::string status;
    if (catalog_ == nullptr)
        status = catalog_state_.loading ? "Reading the list from recomplauncher.com\xE2\x80\xA6" : "No list yet";
    else
        status = std::to_string(catalog_->games.size()) + " of " + std::to_string(catalog_->listed) +
                 " recomps play on PS5";
    if (catalog_state_.offline)
        status += " \xC2\xB7 offline copy";
    paint.body(status, 1840, 80, 22, muted, Align::right);
    paint.body(version_, 1840, 110, 18, Color::rgb(0xffffff, 0.35f), Align::right);
    tabs_.draw(canvas);

    if (catalog_ == nullptr)
    {
        const char *line = catalog_state_.loading ? "Loading the catalog\xE2\x80\xA6" : "The catalog couldn't be loaded.";
        paint.heading(line, 960, 560, 34, Align::center);
        if (!catalog_state_.error.empty())
            paint.body(catalog_state_.error, 960, 610, 22, muted, Align::center);
    }
    else if (view_.empty())
    {
        const char *line = tab_ == Tab::installed ? "Nothing installed yet." : "No recomp matches.";
        paint.heading(line, 960, 560, 34, Align::center);
        if (tab_ == Tab::installed)
            paint.body("Pick a recomp in All recomps and choose Install.", 960, 610, 22, muted,
                       Align::center);
    }
    else
    {
        grid_.draw(canvas);
    }

    const Game *focused = game_at(grid_.focus());
    if (focused != nullptr && overlay_ == Overlay::none)
    {
        const std::string line = focused->name + "  \xC2\xB7  " + catalog_->origin_name(focused->origin);
        paint.body(line, 80, 1046, 24, theme_.text);
    }
    static const ui::Hint hints[] = {
        {ui::Button::cross, "Open"},
        {ui::Button::triangle, "Search"},
        {ui::Button::square, "Refresh"},
        {ui::Button::l1, "Tabs", ui::Button::r1},
        {ui::Button::options, "Menu"},
    };
    if (overlay_ == Overlay::none)
        draw_hints(frame.scene, hints, 5);
}

void App::draw_cell(ui::Canvas &canvas, const Rect &cell, int index, float focus)
{
    const Game *game = game_at(index);
    if (game == nullptr)
        return;
    const float radius = 12.0f;
    const Picture *cover = picture(game->cover, kCoverWidth, kCoverHeight);
    if (cover != nullptr)
    {
        canvas.list.image(cover->texture, cell, hui::gfx::kFullUv, Color::rgb(0xffffff), radius);
    }
    else
    {
        // Until the cover arrives (or when there is none): the name on a colour.
        canvas.list.rounded_rect(cell, radius, placeholder_color(game->id));
        ui::paragraph(canvas.list, fonts_.semibold, game->name, cell.x + 16, cell.y + 44, 24, cell.w - 32, 30,
                      Color::rgb(0xffffff, 0.9f), 4);
        ui::text(canvas.list, fonts_.regular, ui::upper(game->origin), cell.x + 16, cell.y + cell.h - 18, 16,
                 Color::rgb(0xffffff, 0.6f));
    }
    const Installed *copy = installed_copy(game->id);
    const bool working = job_.running && job_.game_id == game->id;
    if (copy == nullptr && !working)
        return;
    // A small plate in the corner: where it is in its life.
    const char *label = working ? "Working" : (needs_game_file(*copy, *game) ? "Needs your file" : "Installed");
    const float width = fonts_.semibold.measure(label, 17) + 24;
    const Rect plate{cell.x + 10, cell.y + 10, width, 32};
    canvas.list.rounded_rect(plate, 16, working ? Color::rgb(0xf5a524) : Color::rgb(kTeal));
    ui::text(canvas.list, fonts_.semibold, label, plate.cx(), plate.y + 22, 17, Color::rgb(0x03282a), Align::center);
    (void)focus;
}

void App::draw_job(ui::Canvas &canvas, const Rect &area)
{
    ui::Painter paint(canvas.list, fonts_, theme_, canvas.glass);
    const Progress &progress = job_.progress;
    const float fraction = progress.total > 0 ? static_cast<float>(progress.done) / static_cast<float>(progress.total) : 0.0f;
    std::string line = stage_text(progress.stage);
    if (progress.stage == Progress::Stage::download && progress.total > 0)
        line += "  " + megabytes(progress.done) + " of " + megabytes(progress.total);
    else if (progress.total > 0)
        line += "  " + std::to_string(static_cast<int>(fraction * 100.0f)) + "%";
    paint.label(line, area.x, area.y + 24, 22, theme_.text);
    paint.progress({area.x, area.y + 42, area.w, 12}, progress.total > 0 ? fraction : 0.05f + 0.05f * std::sin(time_ * 3.0f));
}

void App::draw_game(Frame &frame, ui::Canvas &canvas)
{
    if (open_game_ == nullptr)
        return;
    const Game &game = *open_game_;
    hui::gfx::DrawList &list = frame.overlay;
    ui::Painter paint(list, fonts_, theme_, frame.glass_texture);
    // An opaque page: the grid behind must not show through.
    list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x061014));
    const Picture *hero = picture(game.hero, kHeroWidth, kHeroHeight);
    if (hero != nullptr)
    {
        // Dimmed and fading out, so the title and text stay readable on any art.
        list.image_gradient(hero->texture, {0, 0, 1920, 620}, hui::gfx::kFullUv, Color::rgb(0xffffff, 0.55f),
                            Color::rgb(0xffffff, 0.0f));
        list.gradient_rect({0, 0, 1920, 620}, 0, Color::rgb(0x061014, 0.0f), Color::rgb(0x061014, 0.85f));
    }
    const Picture *cover = picture(game.cover, kCoverWidth, kCoverHeight);
    const Rect poster{80, 300, 300, 450};
    list.shadow(poster, 14, 30, Color::rgb(0x000000, 0.6f));
    if (cover != nullptr)
        list.image(cover->texture, poster, hui::gfx::kFullUv, Color::rgb(0xffffff), 14);
    else
        list.rounded_rect(poster, 14, placeholder_color(game.id));

    const float left = 430;
    paint.heading(fonts_.display.font->fit(game.name, 56, 760), left, 380, 56);
    std::string byline = game.game.empty() ? std::string() : game.game + "  \xC2\xB7  ";
    byline += catalog_ != nullptr ? catalog_->origin_name(game.origin) : game.origin;
    if (!game.author.empty())
        byline += "  \xC2\xB7  by " + game.author;
    paint.body(fonts_.regular.font->fit(byline, 24, 760), left, 428, 24, theme_.text_muted);
    std::string facts = "Version " + (game.version.empty() ? std::string("?") : game.version);
    if (!game.size.empty())
        facts += "  \xC2\xB7  " + game.size;
    if (!game.license.empty())
        facts += "  \xC2\xB7  " + game.license;
    paint.body(facts, left, 466, 22, Color::rgb(kTeal));

    const std::string about = game.blurb.empty() ? game.description : game.blurb;
    float y = ui::paragraph(list, fonts_.regular, about, left, 530, 26, 760, 36, theme_.text, 4);
    y += 24;

    const std::string needs = !game.files_what.empty() ? game.files_what : game.needs;
    if (!needs.empty())
    {
        paint.label("WHAT YOU NEED", left, y, 18, Color::rgb(kTeal));
        ui::paragraph(list, fonts_.regular, needs, left, y + 36, 22, 760, 30, theme_.text_muted, 4);
    }

    // The right column: what can be done, and what is happening.
    const Installed *copy = installed_copy(game.id);
    const Rect panel{1220, 300, 640, 700};
    list.glass(frame.glass_texture, panel, 18, Color::rgb(0x0b1f2a, 0.55f));
    float status_y = 350;
    if (job_.running && job_.game_id == game.id)
    {
        draw_job(canvas, {1250, status_y - 30, 580, 70});
    }
    else if (copy != nullptr)
    {
        std::string status = "Ready to play. It runs in Windows on this PS5 (prospero-win). "
                             "Hold Options and Create for 3 s to close it.";
        if (needs_game_file(*copy, game))
            status = "Installed. Add your game's files, then press Play.";
        else if (!prepared(*copy) && copy->program_choice.empty())
            status = "Play sets the game up first (its own step: your game's files, then its shaders). "
                     "Press Play again when it's back.";
        ui::paragraph(list, fonts_.regular, status, 1250, status_y, 22, 580, 30, theme_.text, 4);
        if (!copy->program.empty())
            paint.body("Program: " + copy->program, 1250, status_y + 130, 20, theme_.text_muted);
    }
    else
    {
        ui::paragraph(list, fonts_.regular,
                      "Installs the recomp's Windows build. It plays right here, in Windows "
                      "for PS5 (prospero-win), with your DualSense.",
                      1250, status_y, 22, 580, 30, theme_.text_muted, 4);
    }
    action_list_.set_active(overlay_ == Overlay::game);
    action_list_.draw(canvas);

    static const ui::Hint hints[] = {{ui::Button::cross, "Choose"}, {ui::Button::circle, "Back"}};
    if (overlay_ == Overlay::game)
        draw_hints(list, hints, 2);
}

void App::draw_files(ui::Canvas &canvas)
{
    hui::gfx::DrawList &list = canvas.list;
    ui::Painter paint(list, fonts_, theme_, canvas.glass);
    list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 0.55f));
    const std::string heading = files_input_label_.empty() ? "Pick your game file" : files_input_label_;
    paint.heading(heading, 360, 150, files_input_label_.empty() ? 40.0f : 30.0f);
    const std::string where = files_folder_.empty() ? "Choose a drive" : files_folder_;
    paint.body(where, 360, 194, 22, theme_.text_muted);
    files_list_.draw(canvas);
    static const ui::Hint hints[] = {
        {ui::Button::cross, "Open"}, {ui::Button::square, "Use this folder"}, {ui::Button::circle, "Up"}};
    draw_hints(list, hints, 3);
}

void App::draw_options(ui::Canvas &canvas)
{
    hui::gfx::DrawList &list = canvas.list;
    ui::Painter paint(list, fonts_, theme_, canvas.glass);
    list.glass(canvas.glass, {340, 380, 1240, 650}, 20, Color::rgb(0x0b1f2a, 0.8f));
    paint.heading("Launch options", 360, 430, 32);
    paint.body("Arguments for the game, or NAME=value %command% arguments, as on Steam.", 360, 466, 20,
               theme_.text_muted);
    const Rect field{360, 490, 1200, 80};
    paint.field(field, options_text_.empty() ? "--fullscreen" : options_text_, true, ui::Look{1.0f, 0.0f, false});
    keyboard_.draw(canvas);
}

void App::draw_settings(ui::Canvas &canvas)
{
    hui::gfx::DrawList &list = canvas.list;
    ui::Painter paint(list, fonts_, theme_, canvas.glass);
    list.rounded_rect({0, 0, 1920, 1080}, 0, Color::rgb(0x000000, 0.55f));
    const std::string name = open_game_ != nullptr ? open_game_->name : std::string();
    paint.heading(name + " settings", 360, 150, 40);
    paint.body("Saved for the next start, in the game's own settings file.", 360, 194, 22, theme_.text_muted);
    settings_list_.draw(canvas);
    static const ui::Hint hints[] = {{ui::Button::dpad, "Change"}, {ui::Button::circle, "Back"}};
    draw_hints(list, hints, 2);
}

void App::draw_search(ui::Canvas &canvas)
{
    hui::gfx::DrawList &list = canvas.list;
    ui::Painter paint(list, fonts_, theme_, canvas.glass);
    list.glass(canvas.glass, {340, 470, 1240, 560}, 20, Color::rgb(0x0b1f2a, 0.7f));
    const Rect field{360, 490, 1200, 80};
    paint.field(field, query_.empty() ? "Name, game or console" : query_, true, ui::Look{1.0f, 0.0f, false});
    keyboard_.draw(canvas);
}

} // namespace rl
