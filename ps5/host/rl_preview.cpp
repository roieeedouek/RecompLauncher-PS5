// RecompLauncher for PS5 - The app on a PC: real data, scripted buttons, PNG pictures.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// usage: rl_preview <assets dir> <output dir> <data root> <import root>
//
// Runs the same App and Service as the console build, through Mesa's
// surfaceless EGL, against recomplauncher.com and a local import folder.
// A script presses buttons and photographs each screen, so the interface is
// looked at before it goes near a console.

#include "core/save_file.hpp"
#include "gfx/gl_program.hpp"
#include "gfx/renderer.hpp"
#include "rl/app.hpp"
#include "rl/files.hpp"
#include "rl/http.hpp"
#include "rl/wine.hpp"
#include "ui/fonts.hpp"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GL/glcorearb.h>

#define STBI_WRITE_NO_STDIO
#include "third_party/stb/stb_image_write.h"

#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace
{

bool open_context()
{
    auto get_platform_display = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay display = get_platform_display != nullptr
                             ? get_platform_display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr)
                             : eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0;
    EGLint minor = 0;
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, &major, &minor) || !eglBindAPI(EGL_OPENGL_API))
        return false;
    const EGLint attributes[] = {EGL_CONTEXT_MAJOR_VERSION,       4, EGL_CONTEXT_MINOR_VERSION, 5,
                                 EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT,
                                 EGL_NONE};
    EGLContext context = eglCreateContext(display, EGL_NO_CONFIG_KHR, EGL_NO_CONTEXT, attributes);
    return context != EGL_NO_CONTEXT && eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context);
}

bool load_font(hui::gfx::Renderer &renderer, const std::string &path, hui::gfx::Font *font, hui::ui::FontRef *ref)
{
    std::string data;
    if (!hui::save::read_file(path, &data) || !font->load(data))
    {
        std::fprintf(stderr, "cannot load font %s\n", path.c_str());
        return false;
    }
    ref->font = font;
    ref->texture = renderer.batch().create_font_texture(*font);
    return true;
}

void append(void *context, void *data, int size)
{
    static_cast<std::string *>(context)->append(static_cast<const char *>(data), static_cast<std::size_t>(size));
}

void save_png(const std::string &path, int width, int height)
{
    std::vector<unsigned char> pixels(static_cast<std::size_t>(width) * height * 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    stbi_flip_vertically_on_write(1);
    std::string png;
    stbi_write_png_to_func(append, &png, width, height, 4, pixels.data(), width * 4);
    rl::files::write_atomic(path, png);
    std::fprintf(stderr, "wrote %s\n", path.c_str());
}

// One scripted step: wait (real seconds, so the workers can finish), press,
// and maybe take a picture after the wait.
struct Step
{
    float wait;
    std::uint32_t press;
    hui::Direction nav;
    const char *capture;
};

constexpr std::uint32_t bit(hui::Action action)
{
    return hui::action_bit(action);
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 5)
    {
        std::fprintf(stderr, "usage: %s <assets dir> <output dir> <data root> <import root>\n", argv[0]);
        return 2;
    }
    const std::string assets = argv[1];
    const std::string output = argv[2];
    const int width = 1920;
    const int height = 1080;
    if (!open_context())
    {
        std::fprintf(stderr, "no surfaceless EGL OpenGL 4.5 context\n");
        return 1;
    }
    hui::gfx::set_glsl_prefix("#version 450 core\n");
    hui::gfx::Renderer renderer;
    hui::gfx::Font regular, semibold, display, mono, pixel, hand;
    hui::ui::Fonts fonts;
    if (!renderer.init() || !load_font(renderer, assets + "/fonts/inter-regular.huifont", &regular, &fonts.regular) ||
        !load_font(renderer, assets + "/fonts/inter-semibold.huifont", &semibold, &fonts.semibold) ||
        !load_font(renderer, assets + "/fonts/montserrat-medium.huifont", &display, &fonts.display) ||
        !load_font(renderer, assets + "/fonts/dejavu-sans-mono.huifont", &mono, &fonts.mono) ||
        !load_font(renderer, assets + "/fonts/press-start-2p.huifont", &pixel, &fonts.pixel) ||
        !load_font(renderer, assets + "/fonts/patrick-hand.huifont", &hand, &fonts.hand))
        return 1;

    rl::http::init();
    rl::Places places;
    places.data_root = argv[3];
    places.games_root = argv[4];
    rl::wine::Layout layout;
    layout.root = std::string(argv[3]) + "/wine";
    rl::Service service(places, layout, std::string(argv[3]) + "/wine-template");
    service.start();
    rl::Textures textures;
    textures.create = [&](int w, int h, const std::uint8_t *rgba) { return renderer.batch().create_texture(w, h, rgba); };
    textures.destroy = [](std::uint32_t texture)
    {
        const GLuint name = texture;
        glDeleteTextures(1, &name);
    };
    rl::App app(fonts, service, textures, "0.1.0 preview");
    rl::Frame frame;
    frame.glass_texture = renderer.glass_texture();

    GLuint target = 0;
    GLuint storage = 0;
    glGenFramebuffers(1, &target);
    glGenRenderbuffers(1, &storage);
    glBindRenderbuffer(GL_RENDERBUFFER, storage);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
    glBindFramebuffer(GL_FRAMEBUFFER, target);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, storage);

    using hui::Action;
    using hui::Direction;
    const std::vector<Step> script = {
        {8.0f, 0, Direction::none, "01-home"},
        {0.6f, 0, Direction::right, nullptr},
        {0.6f, 0, Direction::down, nullptr},
        {3.0f, 0, Direction::none, "02-home-moved"},
        {0.6f, bit(Action::page_next), Direction::none, nullptr},
        {3.0f, 0, Direction::none, "03-installed"},
        {0.6f, bit(Action::confirm), Direction::none, nullptr},
        {4.0f, 0, Direction::none, "04-game-installed"},
        {0.6f, bit(Action::back), Direction::none, nullptr},
        {0.6f, bit(Action::page_prev), Direction::none, nullptr},
        {0.6f, bit(Action::confirm), Direction::none, nullptr},
        {4.0f, 0, Direction::none, "05-game-new"},
        {0.6f, bit(Action::back), Direction::none, nullptr},
        {0.6f, bit(Action::north), Direction::none, nullptr},
        {0.6f, 0, Direction::down, nullptr},
        {0.6f, bit(Action::confirm), Direction::none, nullptr},
        {2.0f, 0, Direction::none, "06-search"},
        {0.6f, bit(Action::back), Direction::none, nullptr},
        {0.6f, bit(Action::menu), Direction::none, nullptr},
        {1.0f, 0, Direction::none, "07-menu"},
    };
    std::size_t step = 0;
    float waited = 0.0f;
    const float dt = 1.0f / 60.0f;
    while (step < script.size())
    {
        hui::InputFrame input;
        input.connected = true;
        waited += dt;
        const Step &now = script[step];
        const bool act = waited >= now.wait;
        if (act)
        {
            input.pressed = now.press;
            input.nav = now.nav;
        }
        app.update(input, dt);
        app.draw(frame);
        renderer.begin();
        renderer.backdrop(frame.backdrop);
        renderer.draw(frame.scene);
        if (frame.glass)
            renderer.glass();
        renderer.draw(frame.overlay);
        // The capture is the frame before the step's input acts.
        if (act && now.capture != nullptr)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, target);
            glClearColor(0, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            renderer.present(target, width, height);
            glBindFramebuffer(GL_FRAMEBUFFER, target);
            save_png(output + "/" + now.capture + ".png", width, height);
        }
        if (act)
        {
            ++step;
            waited = 0.0f;
        }
        // Real time passes too, so downloads and decodes land between frames.
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    service.stop();
    return 0;
}
