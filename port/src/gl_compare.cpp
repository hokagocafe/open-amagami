#include "gl_compare.hpp"

#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>
#include <memory>

#include "gfx.hpp"
#include "gl_renderer.hpp"

namespace amg {

namespace {

struct Context {
    SDL_Window* window = nullptr;
    SDL_GLContext gl = nullptr;
    std::unique_ptr<GlRenderer> renderer;
    bool failed = false;
};

Context& context() {
    static Context c;
    return c;
}

// A hidden window with an OpenGL 3.3 core context, made on the first call, on the calling thread (the machine's).
GlRenderer* renderer() {
    Context& c = context();
    if (c.renderer || c.failed) return c.renderer.get();
    c.failed = true;
    GlRenderer::before_context();
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "GLCMP no video: %s\n", SDL_GetError());
        return nullptr;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    const bool es = std::getenv("AMG_GL_ES") != nullptr;  // the context Android has, checked here (android-design.md)
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, es ? 0 : 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, es ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
    c.window = SDL_CreateWindow("amagami_vm", 64, 64, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    if (!c.window || !(c.gl = SDL_GL_CreateContext(c.window))) {
        std::fprintf(stderr, "GLCMP no context: %s\n", SDL_GetError());
        return nullptr;
    }
    c.renderer = GlRenderer::create(reinterpret_cast<GlRenderer::GetProc>(SDL_GL_GetProcAddress), SCREEN_W, SCREEN_H);
    if (!c.renderer) return nullptr;
    c.renderer->set_render_scale(1);
    c.failed = false;
    return c.renderer.get();
}

}  // namespace

bool gl_compare_wanted() {
    static const bool on = std::getenv("AMG_GL_COMPARE") != nullptr;
    return on;
}

void gl_compare_shot(const Graphics& graphics, const std::string& path) {
    GlRenderer* r = renderer();
    if (!r) return;
    std::shared_ptr<const Scene> scene = graphics.scene();
    r->draw_scene(Graphics::view_scene(*scene));
    std::vector<uint8_t> gpu;
    if (!r->read_scene(gpu)) return;
    const std::vector<uint8_t> cpu = Graphics::render_scene(*scene, true);
    if (cpu.size() != gpu.size()) return;
    long long sum = 0;
    int worst = 0;
    size_t over = 0;
    for (size_t i = 0; i < cpu.size(); ++i) {
        const int d = std::abs(int(cpu[i]) - int(gpu[i]));
        sum += d;
        worst = std::max(worst, d);
        if (d > 8) ++over;
    }
    // AMG_GL_COMPARE=1 prints to stderr; any other value is a file the line is appended to (the replay harness keeps no stderr).
    const std::string where = std::getenv("AMG_GL_COMPARE");
    FILE* out = where == "1" ? stderr : std::fopen(where.c_str(), "a");
    if (!out) return;
    std::fprintf(out, "GLCMP %s items=%zu mean=%.3f max=%d over8=%.3f%%\n", path.c_str(), scene->items.size(),
                 double(sum) / double(cpu.size()), worst, 100.0 * double(over) / double(cpu.size()));
    if (out != stderr) std::fclose(out);
    if (std::getenv("AMG_GL_COMPARE_PNG")) Graphics::write_png(path + ".gl.png", gpu, SCREEN_W, SCREEN_H);
}

}  // namespace amg
