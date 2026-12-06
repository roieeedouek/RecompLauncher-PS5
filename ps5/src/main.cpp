// RecompLauncher for PS5 - Entry point.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Asks for /data access (Lapy, through the ELF loader on port 9021), opens
// the display, controller and sound, then runs the app every frame: read
// input, update, play the sounds it asked for, draw, present.

#include "audio/cues.hpp"
#include "audio/mixer.hpp"
#include "core/input.hpp"
#include "core/save_file.hpp"
#include "gfx/canvas.hpp"
#include "gfx/renderer.hpp"
#include "platform/ps5/audio_out.hpp"
#include "platform/ps5/display_egl.hpp"
#include "platform/ps5/elevation.hpp"
#include "platform/ps5/pad.hpp"
#include "platform/ps5/system.hpp"
#include "rl/app.hpp"
#include "rl/files.hpp"
#include "rl/http.hpp"
#include "rl/wine.hpp"
#include "ui/fonts.hpp"

#include <GL/glcorearb.h>

#include <cstdio>
#include <span>
#include <string>
#include <vector>

extern "C" int sceSystemServiceLoadExec(const char *path, char *const argv[]);

namespace
{

constexpr const char *kTitleId = "PPSA97700";
constexpr const char *kDataRoot = "/data/recomplauncher";

// An elevated title has the console's root instead of its sandbox, so /app0
// is gone: its files are read from the install folder then.
std::string find_install_folder()
{
    const std::string candidates[] = {
        "/app0",
        std::string("/data/homebrew/") + kTitleId,
        std::string("/mnt/sandbox/") + kTitleId + "_000/app0",
    };
    for (const std::string &folder : candidates)
    {
        if (rl::files::is_dir(folder + "/assets"))
            return folder;
    }
    return "/app0";
}

bool load_font(hui::gfx::Renderer &renderer, const std::string &assets, const char *name, hui::gfx::Font *font,
               hui::ui::FontRef *ref)
{
    std::string data;
    if (!hui::save::read_file(assets + "/fonts/" + name, &data) || !font->load(data))
    {
        hui::sys::log("[RL] font %s failed", name);
        return false;
    }
    ref->font = font;
    ref->texture = renderer.batch().create_font_texture(*font);
    return true;
}

// The frame as drawn, bottom row first, as a 24-bit BMP (developer pictures).
bool save_picture(const std::string &path, int width, int height)
{
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    const std::uint32_t row = (static_cast<std::uint32_t>(width) * 3 + 3) & ~3u;
    const std::uint32_t size = 54 + row * static_cast<std::uint32_t>(height);
    std::string out(size, '\0');
    const auto put = [&](std::size_t at, std::uint32_t value)
    {
        for (int i = 0; i < 4; ++i)
            out[at + i] = static_cast<char>(value >> (8 * i));
    };
    out[0] = 'B';
    out[1] = 'M';
    put(2, size);
    put(10, 54);
    put(14, 40);
    put(18, static_cast<std::uint32_t>(width));
    put(22, static_cast<std::uint32_t>(height));
    out[26] = 1;
    out[28] = 24;
    put(34, size - 54);
    for (int y = 0; y < height; ++y)
    {
        const unsigned char *in = pixels.data() + static_cast<std::size_t>(y) * width * 4;
        char *line = out.data() + 54 + static_cast<std::size_t>(y) * row;
        for (int x = 0; x < width; ++x)
        {
            line[x * 3 + 0] = static_cast<char>(in[x * 4 + 2]);
            line[x * 3 + 1] = static_cast<char>(in[x * 4 + 1]);
            line[x * 3 + 2] = static_cast<char>(in[x * 4 + 0]);
        }
    }
    return rl::files::write_atomic(path, out);
}

// The title restarts into the Windows runner (prospero-win's program, packed
// beside eboot.bin) with the game's profile. When the game ends, the runner
// starts /app0/eboot.bin again: RecompLauncher. Once /data is granted /app0
// isn't visible, and the sandbox's view of the same folder is tried next.
void start_runner(const std::string &profile, rl::Service *service, hui::ps5::Pad *pad)
{
    const std::string word = "profile=" + profile;
    char *argv[] = {const_cast<char *>(word.c_str()), nullptr};
    const std::string paths[] = {"/app0/wine-runner.bin",
                                 std::string("/mnt/sandbox/") + kTitleId + "_000/app0/wine-runner.bin"};
    hui::sys::log("[RL] starting %s in the runner", profile.c_str());
    service->stop();
    pad->close();
    std::fflush(stdout);
    for (const std::string &path : paths)
    {
        const int result = sceSystemServiceLoadExec(path.c_str(), argv);
        hui::sys::log("[RL] LoadExec %s failed rc=0x%08x", path.c_str(), static_cast<unsigned>(result));
    }
    // Nothing started: this process can't carry on without its workers.
    hui::sys::quit();
}

std::string read_version(const std::string &install)
{
    std::string text;
    if (!hui::save::read_file(install + "/sce_sys/param.json", &text, 64 * 1024))
        return "PS5";
    rl::json::Value param;
    if (!rl::json::parse(text, &param))
        return "PS5";
    return "PS5 " + std::string(param["contentVersion"].str("?"));
}

} // namespace

int main()
{
    using namespace hui;
    sys::log("[RL] entry");
    // Before anything else and on one thread: the helper takes the title's
    // process over for a moment.
    const elevation::Status elevated = elevation::request(elevation::Capability::filesystem);
    sys::log("[RL] elevation status=%u path=%s", static_cast<unsigned>(elevated), elevation::path());
    const bool has_data = elevated == elevation::Status::ok;
    if (has_data)
    {
        rl::files::make_dirs(kDataRoot);
        // The log goes to /data for FTP; few large writes, since each small
        // one to /data costs tens of milliseconds there.
        const std::string log_path = std::string(kDataRoot) + "/log.txt";
        if (std::freopen(log_path.c_str(), "w", stdout) != nullptr)
            std::setvbuf(stdout, nullptr, _IOFBF, 64 * 1024);
        sys::log("[RL] log file open, elevation path=%s", elevation::path());
    }
    const std::string install = find_install_folder();
    const std::string assets = install + "/assets";
    sys::log("[RL] install folder %s", install.c_str());

    ps5::Display display;
    if (!display.open(1920, 1080))
    {
        sys::log("[RL] fatal: display open failed");
        sys::park();
    }
    gfx::Renderer renderer;
    gfx::Font regular, semibold, display_font, mono, pixel, hand;
    ui::Fonts fonts;
    const bool drawn = renderer.init() && load_font(renderer, assets, "inter-regular.huifont", &regular, &fonts.regular) &&
                       load_font(renderer, assets, "inter-semibold.huifont", &semibold, &fonts.semibold) &&
                       load_font(renderer, assets, "montserrat-medium.huifont", &display_font, &fonts.display) &&
                       load_font(renderer, assets, "dejavu-sans-mono.huifont", &mono, &fonts.mono) &&
                       load_font(renderer, assets, "press-start-2p.huifont", &pixel, &fonts.pixel) &&
                       load_font(renderer, assets, "patrick-hand.huifont", &hand, &fonts.hand);
    if (!drawn)
    {
        sys::log("[RL] fatal: renderer or fonts failed");
        sys::park();
    }

    ps5::Pad pad;
    pad.open();
    InputTracker tracker;
    audio::Mixer mixer;
    ps5::AudioOut audio_out;
    audio_out.start(mixer);
    audio::SoundBank sounds;
    const auto bank = sounds.load(assets + "/audio/sfx");
    sys::log("[RL] sounds files=%d rejected=%d", bank.files, bank.rejected);

    rl::http::init();
    rl::Places places;
    places.data_root = kDataRoot;
    rl::wine::Layout layout;
    places.games_root = layout.games();
    rl::Service service(places, layout, install + "/wine-template");
    service.start();
    rl::Textures textures;
    textures.create = [&](int w, int h, const std::uint8_t *rgba) { return renderer.batch().create_texture(w, h, rgba); };
    textures.destroy = [](std::uint32_t texture)
    {
        const GLuint name = texture;
        glDeleteTextures(1, &name);
    };
    rl::App app(fonts, service, textures, read_version(install));
    rl::Frame frame;
    frame.glass_texture = renderer.glass_texture();
    if (!has_data)
        sys::log("[RL] no /data access: installs will fail until elevation works");

    // Developer requests come through the install folder, which a PC can write
    // over FTP: dev/request.txt holds one line, "<verb> <argument> <token>",
    // honoured once per token. Verbs: open <id>, install <id>, play <id>,
    // gamefile <id>=<path>, program, options, sharecpu, padmouse,
    // setting <id>=<setting id>:<choice>, shot <name>.
    const std::string request_path = install + "/dev/request.txt";
    const std::string dev_root = std::string(kDataRoot) + "/dev";
    std::string handled_token;
    std::string shot_name;
    gfx::Canvas capture;
    constexpr int kShotWidth = 960;
    constexpr int kShotHeight = 540;
    const auto poll_request = [&]()
    {
        std::string request;
        if (!rl::files::read_file(request_path, &request, 256))
            return;
        char verb[16] = {};
        char argument[200] = {};
        char token[64] = {};
        if (std::sscanf(request.c_str(), "%15s %199s %63s", verb, argument, token) != 3 || handled_token == token)
            return;
        handled_token = token;
        // Once only, across launches too.
        rl::files::remove_tree(request_path);
        const std::string what = verb;
        bool ok = true;
        if (what == "open")
            ok = app.open_by_id(argument);
        else if (what == "play")
            ok = app.play_by_id(argument);
        else if (what == "program")
        {
            // program <id>=<path in the game's folder>
            const std::string pair = argument;
            const std::size_t equals = pair.find('=');
            ok = equals != std::string::npos && app.program_by_id(pair.substr(0, equals), pair.substr(equals + 1));
        }
        else if (what == "options")
        {
            // options <id>=<launch options, + for each space>
            std::string pair = argument;
            for (char &c : pair)
                c = c == '+' ? ' ' : c;
            const std::size_t equals = pair.find('=');
            ok = equals != std::string::npos && app.options_by_id(pair.substr(0, equals), pair.substr(equals + 1));
        }
        else if (what == "sharecpu")
        {
            // sharecpu <id>=on|off
            const std::string pair = argument;
            const std::size_t equals = pair.find('=');
            ok = equals != std::string::npos && app.share_cpu_by_id(pair.substr(0, equals), pair.substr(equals + 1) == "on");
        }
        else if (what == "padmouse")
        {
            // padmouse <id>=on|off
            const std::string pair = argument;
            const std::size_t equals = pair.find('=');
            ok = equals != std::string::npos && app.pad_pointer_by_id(pair.substr(0, equals), pair.substr(equals + 1) == "on");
        }
        else if (what == "setting")
        {
            // setting <id>=<setting id>:<choice number, from 0>
            const std::string pair = argument;
            const std::size_t equals = pair.find('=');
            const std::size_t colon = pair.rfind(':');
            const bool parts = equals != std::string::npos && colon != std::string::npos && colon > equals;
            const std::string choice = parts ? pair.substr(colon + 1) : std::string();
            const bool number = !choice.empty() && choice.find_first_not_of("0123456789") == std::string::npos;
            ok = parts && number &&
                 app.setting_by_id(pair.substr(0, equals), pair.substr(equals + 1, colon - equals - 1), std::stoi(choice));
        }
        else if (what == "gamefile")
        {
            // gamefile <id>=<console path>: the path may not hold a space.
            const std::string pair = argument;
            const std::size_t equals = pair.find('=');
            ok = equals != std::string::npos && app.game_file_by_id(pair.substr(0, equals), pair.substr(equals + 1));
        }
        else if (what == "install")
            ok = app.install_by_id(argument);
        else if (what == "shot")
            shot_name = argument;
        sys::log("[RL] dev request %s %s token=%s ok=%d", verb, argument, token, ok ? 1 : 0);
    };

    PadSample samples[64];
    std::int64_t last_frame_start = sys::monotonic_us();
    std::uint64_t frames = 0;
    for (;;)
    {
        const std::int64_t now = sys::monotonic_us();
        float dt = frames == 0 ? 1.0f / 60.0f : static_cast<float>(now - last_frame_start) / 1e6f;
        last_frame_start = now;
        if (dt > 0.05f)
            dt = 0.05f; // a hitch must not teleport the animations
        const std::size_t count = pad.read(samples);
        const InputFrame input = tracker.update(std::span<const PadSample>(samples, count), static_cast<std::uint64_t>(now));
        app.update(input, dt);
        for (const audio::CueEvent &event : app.feedback().cues)
            sounds.play(mixer, event.set == audio::SoundSet::count ? audio::SoundSet::glass : event.set, event);
        if (app.feedback().rumble_strength > 0.0f)
            pad.rumble(app.feedback().rumble_strength, app.feedback().rumble_seconds);
        pad.tick(dt);
        const gfx::Color accent = app.accent();
        pad.set_light_bar(static_cast<std::uint8_t>(accent.r * 255.0f), static_cast<std::uint8_t>(accent.g * 255.0f),
                          static_cast<std::uint8_t>(accent.b * 255.0f));

        app.draw(frame);
        renderer.begin();
        renderer.backdrop(frame.backdrop);
        renderer.draw(frame.scene);
        if (frame.glass)
            renderer.glass();
        renderer.draw(frame.overlay);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        renderer.present(0, display.width(), display.height());
        if (!shot_name.empty())
        {
            // The same frame drawn once more into a small target: reading the
            // display surface back is slow.
            if (capture.texture() == 0)
                capture.create(kShotWidth, kShotHeight, 1);
            capture.bind();
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.present(capture.framebuffer(), kShotWidth, kShotHeight);
            glBindFramebuffer(GL_FRAMEBUFFER, capture.framebuffer());
            rl::files::make_dirs(dev_root);
            const bool saved = save_picture(dev_root + "/" + shot_name + ".bmp", kShotWidth, kShotHeight);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            sys::log("[RL] dev picture %s ok=%d", shot_name.c_str(), saved ? 1 : 0);
            shot_name.clear();
        }
        if (!display.swap())
        {
            sys::log("[RL] fatal: swap failed frame=%llu", static_cast<unsigned long long>(frames));
            sys::park();
        }
        ++frames;
        if (frames == 1)
            sys::log("[RL] ready splash_hidden=%d", sys::hide_splash_screen() ? 1 : 0);
        if (frames % 1800 == 0)
            std::fflush(stdout);
        if (frames % 30 == 0)
            poll_request();
        std::string profile;
        if (app.take_play_request(&profile))
            start_runner(profile, &service, &pad);
        if (app.wants_quit())
        {
            sys::log("[RL] closing");
            service.stop();
            pad.close();
            sys::quit();
        }
    }
}
