// RecompLauncher for PS5 - The screens: the catalog, a game's page, Easy Setup.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Platform-neutral: the PS5 entry point and the PC preview both drive it.
// Each frame: update(input, dt) takes the controller, then draw(frame)
// records the frame's draw lists. Network and disk work go through Service.

#pragma once

#include "core/input.hpp"
#include "gfx/backdrop_spec.hpp"
#include "gfx/draw_list.hpp"
#include "rl/play.hpp"
#include "rl/service.hpp"
#include "ui/components/dialog.hpp"
#include "ui/components/grid.hpp"
#include "ui/components/keyboard.hpp"
#include "ui/components/list.hpp"
#include "ui/components/tabs.hpp"
#include "ui/components/toast.hpp"
#include "ui/feedback.hpp"
#include "ui/glyphs.hpp"
#include "ui/fonts.hpp"
#include "ui/theme.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace rl
{

// Turns decoded pictures into GL textures and back; the frame's thread only.
struct Textures
{
    std::function<std::uint32_t(int width, int height, const std::uint8_t *rgba)> create;
    std::function<void(std::uint32_t texture)> destroy;
};

// One frame, back to front: backdrop, scene, [glass capture], overlay.
struct Frame
{
    hui::gfx::BackdropSpec backdrop;
    hui::gfx::DrawList scene;
    hui::gfx::DrawList overlay;
    bool glass = false;
    std::uint32_t glass_texture = 0;
};

class App
{
  public:
    App(const hui::ui::Fonts &fonts, Service &service, Textures textures, std::string version);
    ~App();

    void update(const hui::InputFrame &input, float dt);
    void draw(Frame &frame);

    hui::ui::Feedback &feedback()
    {
        return feedback_;
    }
    // The player asked to close the app (Options, then Close).
    bool wants_quit() const
    {
        return quit_;
    }
    hui::gfx::Color accent() const;
    // Developer requests (see main.cpp): open a game's page, or press Install
    // on it, as the player would. False when the id isn't in the list.
    bool open_by_id(const std::string &id);
    bool install_by_id(const std::string &id);
    bool play_by_id(const std::string &id);
    bool game_file_by_id(const std::string &id, const std::string &path);
    bool program_by_id(const std::string &id, const std::string &program);
    bool options_by_id(const std::string &id, const std::string &text);
    bool share_cpu_by_id(const std::string &id, bool on);
    bool pad_pointer_by_id(const std::string &id, bool on);
    bool setting_by_id(const std::string &id, const std::string &setting_id, int choice);
    // A game ready in the runner: main restarts the title into it.
    bool take_play_request(std::string *profile_id);

  private:
    enum class Tab : int
    {
        all = 0,
        installed = 1,
        search = 2,
    };
    enum class Overlay : std::uint8_t
    {
        none,
        game,
        search,
        files,
        confirm_remove,
        menu,
        options,
        program,
        settings,
    };
    enum class GameAction : int
    {
        play,
        setup,
        install,
        game_file,
        options,
        program,
        settings,
        share_cpu,
        pad_pointer,
        remove,
        cancel,
    };
    struct Picture
    {
        std::uint32_t texture = 0;
        int width = 0;
        int height = 0;
        bool asked = false;
        bool failed = false;
        std::uint64_t used = 0;
    };

    // ---- data ----
    void sync_service();
    void rebuild_view();
    const Game *game_at(int index) const;
    const Installed *installed_copy(const std::string &id) const;
    std::string root_label(const std::string &root) const;

    // ---- pictures ----
    const Picture *picture(const std::string &url, int width, int height);
    void receive_pictures();

    // ---- screens ----
    void update_home(const hui::InputFrame &input);
    void update_game(const hui::InputFrame &input);
    void update_search(const hui::InputFrame &input);
    void update_files(const hui::InputFrame &input);
    void update_confirm(const hui::InputFrame &input);
    void update_menu(const hui::InputFrame &input);
    void update_options(const hui::InputFrame &input);
    void update_program(const hui::InputFrame &input);
    void update_settings(const hui::InputFrame &input);
    void open_settings();
    void rebuild_settings();
    void step_setting(int index, int direction);
    void pick_game_file(const std::string &path);
    void open_game(const Game &game);
    void rebuild_actions();
    void run_action(GameAction action);
    // By value: callers pass one of files_paths_, which this clears.
    void open_files(std::string folder);

    void draw_home(Frame &frame, hui::ui::Canvas &canvas);
    void draw_cell(hui::ui::Canvas &canvas, const hui::gfx::Rect &cell, int index, float focus);
    void draw_game(Frame &frame, hui::ui::Canvas &canvas);
    void draw_job(hui::ui::Canvas &canvas, const hui::gfx::Rect &area);
    void draw_files(hui::ui::Canvas &canvas);
    void draw_search(hui::ui::Canvas &canvas);
    void draw_options(hui::ui::Canvas &canvas);
    void draw_settings(hui::ui::Canvas &canvas);
    void draw_hints(hui::gfx::DrawList &list, const hui::ui::Hint *hints, int count);

    const hui::ui::Fonts &fonts_;
    Service &service_;
    Textures textures_;
    std::string version_;
    hui::ui::Theme theme_;
    hui::ui::Feedback feedback_;
    float time_ = 0.0f;
    std::uint64_t frame_ = 0;
    bool quit_ = false;

    std::shared_ptr<const Catalog> catalog_;
    std::uint64_t catalog_revision_ = 0;
    CatalogState catalog_state_;
    std::vector<Installed> installed_;
    std::uint64_t installed_revision_ = ~0ull;
    JobState job_;
    std::uint64_t job_serial_ = 0;

    Tab tab_ = Tab::all;
    std::string query_;
    // What the on-screen keyboard types into: the search or the launch options.
    std::string *typing_ = &query_;
    std::string options_text_;
    std::string play_profile_; // a profile the runner should start, for main
    std::vector<int> view_; // indices into catalog_->games
    Overlay overlay_ = Overlay::none;
    const Game *open_game_ = nullptr;
    std::string open_game_id_;
    std::vector<GameAction> actions_;
    // The release input behind each game_file row of actions_ ("" for others).
    std::vector<std::string> action_inputs_;
    std::string files_folder_;
    // The input the picker fills: "" for the game file of a release without
    // named inputs; files_input_label_ is its heading.
    std::string files_input_;
    std::string files_input_label_;
    std::vector<std::string> files_paths_; // full paths behind files_list_ rows; "" = up
    std::vector<bool> files_dirs_;
    std::vector<std::string> program_paths_; // behind program_list_ rows; "" = the release's way
    // The open game's settings (from its recomplauncher.json) and the choice
    // each is on; settings_rows_ maps settings_list_ rows to them.
    Manifest settings_manifest_;
    std::vector<SettingState> settings_states_;
    std::vector<int> settings_rows_; // a setting's index; kHeaderRow or kAdvancedRow
    bool show_advanced_ = false;

    hui::ui::TabBar tabs_;
    hui::ui::GridView grid_;
    hui::ui::ListView action_list_;
    hui::ui::ListView files_list_;
    hui::ui::ListView menu_list_;
    hui::ui::ListView program_list_;
    hui::ui::ListView settings_list_;
    hui::ui::Keyboard keyboard_;
    hui::ui::Dialog dialog_;
    hui::ui::ToastStack toasts_;

    std::unordered_map<std::string, Picture> pictures_;
};

} // namespace rl
