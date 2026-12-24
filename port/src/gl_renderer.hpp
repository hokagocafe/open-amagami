#pragma once

// The GPU renderer on OpenGL 3.3 core (D-059): the scene drawn item by item with the arithmetic of `draw()` in gfx.cpp
// (docs/technical/gpu-renderer.md), and the finished picture scaled into a window with the player's filter, screen shape
// and tone. It is the counterpart of D3DPresenter, without a window of its own: the caller makes a GL context current on
// one thread, calls everything from that thread, and swaps the window after `present`. Nothing here depends on SDL or on
// the operating system.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace amg {

struct Scene;  // gfx.hpp
struct Image;

class GlRenderer {
public:
    using GetProc = void* (*)(const char* name);

    // Loads the GL functions through `get_proc` (SDL_GL_GetProcAddress, eglGetProcAddress...) and makes the shaders and
    // the frame-sized textures. Null when a function is missing or a required shader does not compile.
    static std::unique_ptr<GlRenderer> create(GetProc get_proc, int frame_w, int frame_h);
    // Driver workarounds that must be in place before the first GL context of the process is made (call it first).
    static void before_context();
    ~GlRenderer();

    void draw_scene(const Scene& viewed);           // the scene (after Graphics::view_scene) onto the scene texture
    void upload_frame(const uint8_t* bgr);          // a finished software frame (3 bytes a pixel, top row first) instead
    void present(int back_w, int back_h);           // the current source into the bound default framebuffer, letterboxed
    // A picture over the window after `present`: centre and size in window pixels from the top left (the touch buttons).
    void overlay(const std::shared_ptr<Image>& image, float cx, float cy, float w, float h, float alpha, int back_w, int back_h);
    bool read_scene(std::vector<uint8_t>& rgb);     // the scene texture as RGB, top row first (at render scale 1 only)
    bool read_scene_scaled(std::vector<uint8_t>& rgb, int& w, int& h);
    bool read_window(std::vector<uint8_t>& rgb, int w, int h);  // the default framebuffer after `present` (test aid)
    size_t take_uploaded_bytes();

    void set_filter(int mode);       // 0 smooth, 1 sharp bilinear, 2 pixels, 3 bicubic, 4 Lanczos, 5 sharpen
    void set_aspect(int mode);       // 0 fit, 1 fill, 2 stretch, 3 whole multiples, 4 fit over a blurred copy
    void set_tone(float brightness, float gamma);
    void set_render_scale(int k);    // 1..4; 0 follows the window's height
    void render_size(int& w, int& h) const;  // the scene texture's size now (the frame times the render scale)

    struct Impl;

private:
    GlRenderer();
    std::unique_ptr<Impl> impl;
};

}  // namespace amg
