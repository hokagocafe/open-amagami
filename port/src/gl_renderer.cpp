#include "gl_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#include "gfx.hpp"

namespace amg {

namespace {

const double PI = 3.14159265358979323846;

// --- the few GL 3.3 core entry points used, loaded at run time (no GL headers or loader library needed) -------------------

using GLenum = unsigned int;
using GLuint = unsigned int;
using GLint = int;
using GLsizei = int;
using GLboolean = unsigned char;
using GLbitfield = unsigned int;
using GLfloat = float;
using GLchar = char;

#ifdef _WIN32
#define AMG_GLAPI __stdcall
#else
#define AMG_GLAPI
#endif

enum : GLenum {
    GL_TRIANGLES = 0x0004,
    GL_TEXTURE_2D = 0x0DE1,
    GL_UNSIGNED_BYTE = 0x1401,
    GL_RGBA = 0x1908,
    GL_RGBA8 = 0x8058,
    GL_NEAREST = 0x2600,
    GL_LINEAR = 0x2601,
    GL_TEXTURE_MAG_FILTER = 0x2800,
    GL_TEXTURE_MIN_FILTER = 0x2801,
    GL_TEXTURE_WRAP_S = 0x2802,
    GL_TEXTURE_WRAP_T = 0x2803,
    GL_CLAMP_TO_EDGE = 0x812F,
    GL_TEXTURE0 = 0x84C0,
    GL_FRAGMENT_SHADER = 0x8B30,
    GL_VERTEX_SHADER = 0x8B31,
    GL_COMPILE_STATUS = 0x8B81,
    GL_LINK_STATUS = 0x8B82,
    GL_FRAMEBUFFER = 0x8D40,
    GL_COLOR_ATTACHMENT0 = 0x8CE0,
    GL_FRAMEBUFFER_COMPLETE = 0x8CD5,
    GL_COLOR_BUFFER_BIT = 0x4000,
    GL_BLEND = 0x0BE2,
    GL_SCISSOR_TEST = 0x0C11,
    GL_SRC_ALPHA = 0x0302,
    GL_ONE_MINUS_SRC_ALPHA = 0x0303,
    GL_ONE = 1,
    GL_ZERO = 0,
    GL_FUNC_ADD = 0x8006,
    GL_PACK_ALIGNMENT = 0x0D05,
    GL_UNPACK_ALIGNMENT = 0x0CF5,
    GL_VERSION = 0x1F02,
};

#define AMG_GL_FUNCTIONS(X)                                                                                         \
    X(const unsigned char*, GetString, GLenum)                                                                       \
    X(void, GenVertexArrays, GLsizei, GLuint*)                                                                       \
    X(void, BindVertexArray, GLuint)                                                                                 \
    X(GLuint, CreateShader, GLenum)                                                                                  \
    X(void, ShaderSource, GLuint, GLsizei, const GLchar* const*, const GLint*)                                       \
    X(void, CompileShader, GLuint)                                                                                   \
    X(void, GetShaderiv, GLuint, GLenum, GLint*)                                                                     \
    X(void, GetShaderInfoLog, GLuint, GLsizei, GLsizei*, GLchar*)                                                    \
    X(void, DeleteShader, GLuint)                                                                                    \
    X(GLuint, CreateProgram, void)                                                                                   \
    X(void, AttachShader, GLuint, GLuint)                                                                            \
    X(void, LinkProgram, GLuint)                                                                                     \
    X(void, GetProgramiv, GLuint, GLenum, GLint*)                                                                    \
    X(void, GetProgramInfoLog, GLuint, GLsizei, GLsizei*, GLchar*)                                                   \
    X(void, UseProgram, GLuint)                                                                                      \
    X(GLint, GetUniformLocation, GLuint, const GLchar*)                                                              \
    X(void, Uniform1i, GLint, GLint)                                                                                 \
    X(void, Uniform4f, GLint, GLfloat, GLfloat, GLfloat, GLfloat)                                                    \
    X(void, Uniform4i, GLint, GLint, GLint, GLint, GLint)                                                            \
    X(void, GenTextures, GLsizei, GLuint*)                                                                           \
    X(void, DeleteTextures, GLsizei, const GLuint*)                                                                  \
    X(void, BindTexture, GLenum, GLuint)                                                                             \
    X(void, ActiveTexture, GLenum)                                                                                   \
    X(void, TexImage2D, GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void*)                  \
    X(void, TexSubImage2D, GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void*)               \
    X(void, TexParameteri, GLenum, GLenum, GLint)                                                                    \
    X(void, GenSamplers, GLsizei, GLuint*)                                                                           \
    X(void, BindSampler, GLuint, GLuint)                                                                             \
    X(void, SamplerParameteri, GLuint, GLenum, GLint)                                                                \
    X(void, GenFramebuffers, GLsizei, GLuint*)                                                                       \
    X(void, DeleteFramebuffers, GLsizei, const GLuint*)                                                              \
    X(void, BindFramebuffer, GLenum, GLuint)                                                                         \
    X(void, FramebufferTexture2D, GLenum, GLenum, GLenum, GLuint, GLint)                                             \
    X(GLenum, CheckFramebufferStatus, GLenum)                                                                        \
    X(void, Viewport, GLint, GLint, GLsizei, GLsizei)                                                                \
    X(void, Scissor, GLint, GLint, GLsizei, GLsizei)                                                                 \
    X(void, Enable, GLenum)                                                                                          \
    X(void, Disable, GLenum)                                                                                         \
    X(void, BlendFuncSeparate, GLenum, GLenum, GLenum, GLenum)                                                       \
    X(void, BlendEquation, GLenum)                                                                                   \
    X(void, ClearColor, GLfloat, GLfloat, GLfloat, GLfloat)                                                          \
    X(void, Clear, GLbitfield)                                                                                       \
    X(void, DrawArrays, GLenum, GLint, GLsizei)                                                                      \
    X(void, PixelStorei, GLenum, GLint)                                                                              \
    X(void, ReadPixels, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, void*)

struct Gl {
#define AMG_GL_MEMBER(ret, name, ...) ret(AMG_GLAPI* name)(__VA_ARGS__) = nullptr;
    AMG_GL_FUNCTIONS(AMG_GL_MEMBER)
#undef AMG_GL_MEMBER

    bool load(GlRenderer::GetProc get) {
        bool ok = true;
#define AMG_GL_LOAD(ret, name, ...)                                                                 \
    name = reinterpret_cast<ret(AMG_GLAPI*)(__VA_ARGS__)>(get("gl" #name));                         \
    if (!name) {                                                                                    \
        std::fprintf(stderr, "OpenGL: gl%s is missing\n", #name);                                   \
        ok = false;                                                                                 \
    }
        AMG_GL_FUNCTIONS(AMG_GL_LOAD)
#undef AMG_GL_LOAD
        return ok;
    }
};

// --- shaders: the HLSL of d3d_present.cpp, one for one ---------------------------------------------------------------------

// The first lines of every shader. OpenGL ES 3.0 (Android) has the same language as 3.3 core but for them: its fragment
// shaders have no default precision for floats, and a low one for integers and samplers.
const char* HEAD_CORE = "#version 330 core\n";
const char* HEAD_ES = "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\n";

// One triangle that covers the viewport. uv is (0, 0) at the bottom left, as GL's textures: the scene texture keeps its
// first row at the bottom, and a software frame is uploaded bottom row first.
const char* VERTEX = R"(out vec2 uv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
    uv = p;
}
)";

// Shared by the presenting shaders: the source and the player's brightness (x) and gamma (y: 1 / gamma); zw is the blur's
// cover.
const char* PRESENT_HEAD = R"(in vec2 uv;
out vec4 colour;
uniform sampler2D tex;
uniform vec4 tone;
vec3 finish(vec3 c) { return pow(clamp(c * tone.x, 0.0, 1.0), vec3(tone.y)); }
)";

const char* PS_PLAIN = R"(
void main() { colour = vec4(finish(texture(tex, uv).rgb), 1.0); }
)";

const char* PS_SHARP = R"(
void main() {
    vec2 size = vec2(textureSize(tex, 0));
    vec2 scale = 1.0 / (fwidth(uv) * size);
    vec2 at = uv * size;
    vec2 base = floor(at);
    vec2 off = at - base - 0.5;
    vec2 range = 0.5 - 0.5 / max(scale, 1.0);
    vec2 f = (off - clamp(off, -range, range)) * max(scale, 1.0) + 0.5;
    colour = vec4(finish(texture(tex, (base + f) / size).rgb), 1.0);
}
)";

const char* PS_BICUBIC = R"(
vec4 catmull(float t) {
    float t2 = t * t, t3 = t2 * t;
    return vec4(-0.5 * t3 + t2 - 0.5 * t, 1.5 * t3 - 2.5 * t2 + 1.0, -1.5 * t3 + 2.0 * t2 + 0.5 * t, 0.5 * t3 - 0.5 * t2);
}
void main() {
    ivec2 isize = textureSize(tex, 0);
    vec2 at = uv * vec2(isize) - 0.5;
    vec2 base = floor(at);
    vec2 f = at - base;
    vec4 wx = catmull(f.x), wy = catmull(f.y);
    vec3 sum = vec3(0.0);
    for (int j = 0; j < 4; ++j)
        for (int k = 0; k < 4; ++k) {
            ivec2 p = clamp(ivec2(base) + ivec2(k - 1, j - 1), ivec2(0), isize - 1);
            sum += texelFetch(tex, p, 0).rgb * (wx[k] * wy[j]);
        }
    colour = vec4(finish(sum), 1.0);
}
)";

const char* PS_LANCZOS = R"(
float lanczos2(float d) {
    d = abs(d);
    if (d < 0.0001) return 1.0;
    if (d >= 2.0) return 0.0;
    float a = 3.14159265 * d;
    return 2.0 * sin(a) * sin(a * 0.5) / (a * a);
}
void main() {
    ivec2 isize = textureSize(tex, 0);
    vec2 at = uv * vec2(isize) - 0.5;
    vec2 base = floor(at);
    vec2 f = at - base;
    vec3 sum = vec3(0.0);
    float total = 0.0;
    for (int j = 0; j < 4; ++j)
        for (int k = 0; k < 4; ++k) {
            float w = lanczos2(float(k - 1) - f.x) * lanczos2(float(j - 1) - f.y);
            ivec2 p = clamp(ivec2(base) + ivec2(k - 1, j - 1), ivec2(0), isize - 1);
            sum += texelFetch(tex, p, 0).rgb * w;
            total += w;
        }
    colour = vec4(finish(sum / total), 1.0);
}
)";

const char* PS_CAS = R"(
void main() {
    vec2 d = fwidth(uv);
    vec3 c = texture(tex, uv).rgb;
    vec3 n = texture(tex, uv + vec2(0.0, d.y)).rgb, s = texture(tex, uv + vec2(0.0, -d.y)).rgb;
    vec3 e = texture(tex, uv + vec2(d.x, 0.0)).rgb, w = texture(tex, uv + vec2(-d.x, 0.0)).rgb;
    vec3 mn = min(c, min(min(n, s), min(e, w))), mx = max(c, max(max(n, s), max(e, w)));
    vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(0.0001)), 0.0, 1.0));
    vec3 k = amp * -0.125;
    colour = vec4(finish((k * (n + s + e + w) + c) / (1.0 + 4.0 * k)), 1.0);
}
)";

const char* PS_BLUR = R"(
void main() {
    vec2 p = (uv - 0.5) * tone.zw + 0.5;
    vec3 sum = vec3(0.0);
    for (int k = 0; k < 40; ++k) {
        float a = float(k) * 2.39996323;
        float r = 0.07 * sqrt((float(k) + 0.5) / 40.0);
        sum += texture(tex, p + vec2(cos(a), sin(a)) * r).rgb;
    }
    colour = vec4(finish(sum / 40.0 * 0.55), 1.0);
}
)";

// A DrawItem. `target_h` turns GL's window coordinates (origin at the bottom) into the top-down pixel centres that
// draw() and the D3D shader use.
const char* PS_ITEM = R"(out vec4 colour;
uniform vec4 geo;     // centre_x, centre_y, rw, rh
uniform vec4 axes;    // ux, uy, vx, vy
uniform vec4 origin;  // rx, ry, plain (1: a rectangle of colour `light`), target height
uniform ivec4 lim;    // lo_u, hi_u, lo_v, hi_v
uniform vec4 light;   // r, g, b, alpha
uniform sampler2D sprite;
void main() {
    float px = gl_FragCoord.x, py = origin.w - gl_FragCoord.y;
    float dx = px - geo.x, dy = py - geo.y;
    float u = geo.z * 0.5 + dx * axes.x + dy * axes.y;
    float v = geo.w * 0.5 + dx * axes.z + dy * axes.w;
    if (!(u >= 0.0 && u < geo.z && v >= 0.0 && v < geo.w)) discard;
    if (origin.z > 0.5) {
        colour = vec4(clamp(light.rgb, 0.0, 1.0), clamp(light.a, 0.0, 1.0));
        return;
    }
    float su = origin.x + u - 0.5, sv = origin.y + v - 0.5;
    float fu = fract(su), fv = fract(sv);
    int u0 = int(floor(su)), v0 = int(floor(sv));
    int ua = clamp(u0, lim.x, lim.y), ub = clamp(u0 + 1, lim.x, lim.y);
    int va = clamp(v0, lim.z, lim.w), vb = clamp(v0 + 1, lim.z, lim.w);
    vec4 t00 = texelFetch(sprite, ivec2(ua, va), 0), t10 = texelFetch(sprite, ivec2(ub, va), 0);
    vec4 t01 = texelFetch(sprite, ivec2(ua, vb), 0), t11 = texelFetch(sprite, ivec2(ub, vb), 0);
    vec4 t = mix(mix(t00, t10, fu), mix(t01, t11, fu), fv);
    float a = clamp(t.a * (255.0 / 128.0) * clamp(light.a, 0.0, 1.0), 0.0, 1.0);
    colour = vec4(clamp(t.rgb * light.rgb, 0.0, 1.0), a);
}
)";

struct Program {
    GLuint id = 0;
    GLint tex = -1, tone = -1;
    GLint geo = -1, axes = -1, origin = -1, lim = -1, light = -1, sprite = -1;
};

}  // namespace

struct GlRenderer::Impl {
    Gl gl;
    bool es = false;  // an OpenGL ES context
    int frame_w = 0, frame_h = 0;
    GLuint vao = 0, point = 0, linear = 0;
    GLuint frame_tex = 0;               // the software frame
    GLuint scene_tex = 0, scene_fbo = 0;  // the scene, at `scale` times the frame
    int scale = 0;
    GLuint source = 0;                  // what `present` shows
    Program plain, sharp, bicubic, lanczos, cas, blur, item;
    int aspect = 0, render_scale = 0, filter = 0, last_back_h = 0;
    float brightness = 1.0f, gamma = 1.0f;
    std::vector<uint8_t> rows;

    struct Cached {
        std::weak_ptr<Image> image;
        GLuint tex = 0;
    };
    std::unordered_map<const Image*, Cached> textures;
    size_t uploaded = 0;

    GLuint shader(GLenum kind, const char* a, const char* b) {
        GLuint s = gl.CreateShader(kind);
        const char* parts[3] = {es ? HEAD_ES : HEAD_CORE, a, b ? b : ""};
        gl.ShaderSource(s, 3, parts, nullptr);
        gl.CompileShader(s);
        GLint ok = 0;
        gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048] = {};
            gl.GetShaderInfoLog(s, sizeof log, nullptr, log);
            std::fprintf(stderr, "OpenGL shader: %s\n", log);
            gl.DeleteShader(s);
            return 0;
        }
        return s;
    }

    bool program(Program& p, const char* head, const char* body) {
        GLuint vs = shader(GL_VERTEX_SHADER, VERTEX, nullptr), fs = shader(GL_FRAGMENT_SHADER, head, body);
        if (!vs || !fs) return false;
        p.id = gl.CreateProgram();
        gl.AttachShader(p.id, vs);
        gl.AttachShader(p.id, fs);
        gl.LinkProgram(p.id);
        gl.DeleteShader(vs);
        gl.DeleteShader(fs);
        GLint ok = 0;
        gl.GetProgramiv(p.id, GL_LINK_STATUS, &ok);
        if (!ok) {
            char log[2048] = {};
            gl.GetProgramInfoLog(p.id, sizeof log, nullptr, log);
            std::fprintf(stderr, "OpenGL program: %s\n", log);
            return false;
        }
        for (auto [loc, name] : {std::pair<GLint*, const char*>{&p.tex, "tex"}, {&p.tone, "tone"}, {&p.geo, "geo"}, {&p.axes, "axes"},
                                 {&p.origin, "origin"}, {&p.lim, "lim"}, {&p.light, "light"}, {&p.sprite, "sprite"}})
            *loc = gl.GetUniformLocation(p.id, name);
        return true;
    }

    GLuint make_texture(int w, int h, const void* rgba) {
        GLuint t = 0;
        gl.GenTextures(1, &t);
        gl.BindTexture(GL_TEXTURE_2D, t);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
        gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        return t;
    }

    // Sprites keep their first row at texel row 0: the item shader addresses texels, so no flip is needed.
    GLuint texture_of(const ImagePtr& image) {
        auto it = textures.find(image.get());
        if (it != textures.end()) {
            if (it->second.image.lock() == image) return it->second.tex;
            gl.DeleteTextures(1, &it->second.tex);
            textures.erase(it);
        }
        if (image->w <= 0 || image->h <= 0 || image->px.size() < size_t(image->w) * size_t(image->h) * 4) return 0;
        Cached c;
        c.image = image;
        c.tex = make_texture(image->w, image->h, image->px.data());
        uploaded += image->px.size();
        return (textures[image.get()] = c).tex;
    }

    void forget_freed() {
        for (auto it = textures.begin(); it != textures.end();) {
            if (it->second.image.expired()) {
                gl.DeleteTextures(1, &it->second.tex);
                it = textures.erase(it);
            } else {
                ++it;
            }
        }
    }

    bool make_scene_texture(int k) {
        if (scene_fbo) gl.DeleteFramebuffers(1, &scene_fbo);
        if (scene_tex) gl.DeleteTextures(1, &scene_tex);
        scene_tex = make_texture(frame_w * k, frame_h * k, nullptr);
        gl.GenFramebuffers(1, &scene_fbo);
        gl.BindFramebuffer(GL_FRAMEBUFFER, scene_fbo);
        gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, scene_tex, 0);
        const bool ok = gl.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        scale = k;
        return ok;
    }

    void draw_scene(const Scene& scene) {
        int want = render_scale;
        if (want <= 0) want = std::clamp((last_back_h + frame_h - 1) / std::max(frame_h, 1), 1, 4);
        if (want != scale) make_scene_texture(want);
        const double S = scale;
        const int target_w = frame_w * scale, target_h = frame_h * scale;
        gl.BindFramebuffer(GL_FRAMEBUFFER, scene_fbo);
        gl.Viewport(0, 0, target_w, target_h);
        gl.Disable(GL_SCISSOR_TEST);
        gl.ClearColor(0, 0, 0, 1);
        gl.Clear(GL_COLOR_BUFFER_BIT);
        gl.Enable(GL_SCISSOR_TEST);
        gl.Enable(GL_BLEND);
        gl.BlendEquation(GL_FUNC_ADD);
        gl.UseProgram(item.id);
        gl.Uniform1i(item.sprite, 1);
        gl.ActiveTexture(GL_TEXTURE0 + 1);
        gl.BindSampler(1, 0);
        gl.BindVertexArray(vao);
        for (const DrawItem& obj : scene.items) {
            double alpha = std::min(obj.alpha, 1.0);
            if (alpha <= 0) continue;
            double rx = obj.rect[0], ry = obj.rect[1], rw = obj.rect[2], rh = obj.rect[3];
            double sx = obj.scale[0], sy = obj.scale[1];
            double w = rw * std::fabs(sx), h = rh * std::fabs(sy);
            if (w <= 0 || h <= 0) continue;
            double angle = obj.angle * PI;
            double cos_a = std::cos(angle), sin_a = -std::sin(angle);
            double centre_x = SCREEN_W / 2.0 + obj.centre[0], centre_y = SCREEN_H / 2.0 + obj.centre[1];
            double asx = std::fabs(sx), asy = std::fabs(sy);
            double half_w, half_h, ux, uy, vx, vy;
            if (obj.scale_on_screen) {
                half_w = (std::fabs(rw * cos_a) + std::fabs(rh * sin_a)) / 2 * asx;
                half_h = (std::fabs(rw * sin_a) + std::fabs(rh * cos_a)) / 2 * asy;
                ux = cos_a / asx;
                uy = sin_a / asy;
                vx = -sin_a / asx;
                vy = cos_a / asy;
            } else {
                half_w = (std::fabs(w * cos_a) + std::fabs(h * sin_a)) / 2;
                half_h = (std::fabs(w * sin_a) + std::fabs(h * cos_a)) / 2;
                ux = cos_a * rw / w;
                uy = sin_a * rw / w;
                vx = -sin_a * rh / h;
                vy = cos_a * rh / h;
            }
            auto clampi = [](double v, int lo, int hi) {
                double f = std::floor(v + 0.5);
                if (f < lo) return lo;
                if (f > hi) return hi;
                return int(f);
            };
            int x0 = clampi(centre_x - half_w, 0, SCREEN_W), x1 = clampi(centre_x + half_w, 0, SCREEN_W);
            int y0 = clampi(centre_y - half_h, 0, SCREEN_H), y1 = clampi(centre_y + half_h, 0, SCREEN_H);
            if (obj.clipped) {
                x0 = std::max(x0, int(obj.clip[0]));
                x1 = std::min(x1, int(obj.clip[2]));
                y0 = std::max(y0, int(obj.clip[1]));
                y1 = std::min(y1, int(obj.clip[3]));
            }
            if (x0 >= x1 || y0 >= y1) continue;

            GLuint tex = 0;
            float plain = 0;
            int lim[4] = {0, 0, 0, 0};
            if (!obj.image) {
                plain = 1;
            } else {
                tex = texture_of(obj.image);
                if (!tex) continue;
                lim[0] = int(rx);
                lim[1] = std::min(int(rx + rw) - 1, obj.image->w - 1);
                lim[2] = int(ry);
                lim[3] = std::min(int(ry + rh) - 1, obj.image->h - 1);
            }
            gl.Uniform4f(item.geo, float(centre_x * S), float(centre_y * S), float(rw), float(rh));
            gl.Uniform4f(item.axes, float(ux / S), float(uy / S), float(vx / S), float(vy / S));
            gl.Uniform4f(item.origin, float(rx), float(ry), plain, float(target_h));
            gl.Uniform4i(item.lim, lim[0], lim[1], lim[2], lim[3]);
            gl.Uniform4f(item.light, float(obj.light[0]), float(obj.light[1]), float(obj.light[2]), float(alpha));
            gl.Scissor(x0 * scale, target_h - y1 * scale, (x1 - x0) * scale, (y1 - y0) * scale);
            if (obj.additive) gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ONE, GL_ZERO);
            else gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
            gl.BindTexture(GL_TEXTURE_2D, tex);
            gl.DrawArrays(GL_TRIANGLES, 0, 3);
        }
        gl.Disable(GL_SCISSOR_TEST);
        gl.Disable(GL_BLEND);
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        source = scene_tex;
    }

    // Largest picture with the frame's aspect ratio, centred (the rule of D3DPresenter::draw).
    void present(int back_w, int back_h) {
        last_back_h = back_h;
        if (!source || back_w <= 0 || back_h <= 0) return;
        int w = back_w, h = back_h;
        if (aspect == 2) {
        } else if (aspect == 1) {
            if (w * frame_h < h * frame_w) w = h * frame_w / frame_h;
            else h = w * frame_h / frame_w;
        } else {
            if (w * frame_h > h * frame_w) w = h * frame_w / frame_h;
            else h = w * frame_h / frame_w;
            if (aspect == 3 && w >= frame_w && h >= frame_h) {
                const int k = std::min(w / frame_w, h / frame_h);
                w = k * frame_w;
                h = k * frame_h;
            }
        }
        const int left = (back_w - w) / 2, top = (back_h - h) / 2, bottom = back_h - h - top;
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl.Disable(GL_SCISSOR_TEST);
        gl.Disable(GL_BLEND);
        gl.Viewport(0, 0, back_w, back_h);
        gl.ClearColor(0, 0, 0, 1);
        gl.Clear(GL_COLOR_BUFFER_BIT);
        gl.BindVertexArray(vao);
        gl.ActiveTexture(GL_TEXTURE0);
        gl.BindTexture(GL_TEXTURE_2D, source);
        auto use = [&](const Program& p, float cover_x, float cover_y) {
            gl.UseProgram(p.id);
            gl.Uniform1i(p.tex, 0);
            gl.Uniform4f(p.tone, brightness, 1.0f / std::max(0.1f, gamma), cover_x, cover_y);
        };
        gl.BindSampler(0, linear);
        if (aspect == 4 && (w < back_w || h < back_h)) {
            const float shape = float(frame_w) / float(frame_h), window = float(back_w) / float(back_h);
            use(blur, window < shape ? window / shape : 1.0f, window > shape ? shape / window : 1.0f);
            gl.DrawArrays(GL_TRIANGLES, 0, 3);
        }
        gl.Viewport(left, bottom, w, h);
        const Program* shaders[] = {&plain, &sharp, &plain, &bicubic, &lanczos, &cas};
        use(*shaders[filter >= 0 && filter < 6 ? filter : 0], 1.0f, 1.0f);
        gl.BindSampler(0, filter == 2 ? point : linear);
        gl.DrawArrays(GL_TRIANGLES, 0, 3);
        gl.BindSampler(0, 0);
    }

    // A picture straight on the window, over what `present` drew: centre and size in window pixels, from the top left.
    void overlay(const ImagePtr& image, float cx, float cy, float w, float h, float alpha, int back_w, int back_h) {
        const GLuint tex = image ? texture_of(image) : 0;
        if (!tex || w <= 0 || h <= 0) return;
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        gl.Viewport(0, 0, back_w, back_h);
        gl.Disable(GL_SCISSOR_TEST);
        gl.Enable(GL_BLEND);
        gl.BlendEquation(GL_FUNC_ADD);
        gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ZERO);
        gl.UseProgram(item.id);
        gl.Uniform1i(item.sprite, 1);
        gl.ActiveTexture(GL_TEXTURE0 + 1);
        gl.BindSampler(1, 0);
        gl.BindVertexArray(vao);
        const float iw = float(image->w), ih = float(image->h);
        gl.Uniform4f(item.geo, cx, cy, iw, ih);
        gl.Uniform4f(item.axes, iw / w, 0, 0, ih / h);
        gl.Uniform4f(item.origin, 0, 0, 0, float(back_h));
        gl.Uniform4i(item.lim, 0, image->w - 1, 0, image->h - 1);
        gl.Uniform4f(item.light, 1, 1, 1, alpha);
        gl.BindTexture(GL_TEXTURE_2D, tex);
        gl.DrawArrays(GL_TRIANGLES, 0, 3);
        gl.Disable(GL_BLEND);
    }

    bool read(std::vector<uint8_t>& rgb, int& w, int& h) {
        if (!scene_fbo) return false;
        w = frame_w * scale;
        h = frame_h * scale;
        return read_fbo(scene_fbo, rgb, w, h);
    }
    bool read_fbo(unsigned fbo, std::vector<uint8_t>& rgb, int w, int h) {
        std::vector<uint8_t> up(size_t(w) * size_t(h) * 4);  // RGBA: the one format OpenGL ES promises to read
        gl.BindFramebuffer(GL_FRAMEBUFFER, fbo);
        gl.PixelStorei(GL_PACK_ALIGNMENT, 1);
        gl.ReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, up.data());
        gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
        rgb.resize(size_t(w) * size_t(h) * 3);
        for (int y = 0; y < h; ++y) {
            const uint8_t* from = up.data() + size_t(h - 1 - y) * size_t(w) * 4;
            uint8_t* to = rgb.data() + size_t(y) * size_t(w) * 3;
            for (int x = 0; x < w; ++x)
                for (int k = 0; k < 3; ++k) to[x * 3 + k] = from[x * 4 + k];
        }
        return true;
    }
};

void GlRenderer::before_context() {
#ifndef _WIN32
    // Mesa's radeonsi with delta colour compression gives a few wrong texels now and then on a Radeon Vega 8 (Raven):
    // about one replay in four had a 6x4 patch or a sprite edge off by up to 170 levels; with AMD_DEBUG=nodcc every run
    // is the same and within the CPU comparison's threshold (gpu-renderer.md, LX-12a). Only that driver reads the
    // variable; a value the player set is left alone.
    setenv("AMD_DEBUG", "nodcc", 0);
#endif
}

GlRenderer::GlRenderer() : impl(new Impl) {}
GlRenderer::~GlRenderer() = default;

std::unique_ptr<GlRenderer> GlRenderer::create(GetProc get_proc, int frame_w, int frame_h) {
    std::unique_ptr<GlRenderer> r(new GlRenderer);
    Impl& m = *r->impl;
    if (!m.gl.load(get_proc)) return nullptr;
    const unsigned char* version = m.gl.GetString(GL_VERSION);
    m.es = version && std::strncmp(reinterpret_cast<const char*>(version), "OpenGL ES", 9) == 0;
    m.frame_w = frame_w;
    m.frame_h = frame_h;
    if (!m.program(m.plain, PRESENT_HEAD, PS_PLAIN) || !m.program(m.sharp, PRESENT_HEAD, PS_SHARP) ||
        !m.program(m.item, PS_ITEM, nullptr))
        return nullptr;
    // The extra filters are optional, as on D3D: one that does not compile falls back to smooth.
    if (!m.program(m.bicubic, PRESENT_HEAD, PS_BICUBIC)) m.bicubic = m.plain;
    if (!m.program(m.lanczos, PRESENT_HEAD, PS_LANCZOS)) m.lanczos = m.plain;
    if (!m.program(m.cas, PRESENT_HEAD, PS_CAS)) m.cas = m.plain;
    if (!m.program(m.blur, PRESENT_HEAD, PS_BLUR)) m.blur = m.plain;
    m.gl.GenVertexArrays(1, &m.vao);
    m.gl.GenSamplers(1, &m.point);
    m.gl.GenSamplers(1, &m.linear);
    for (auto [s, f] : {std::pair<GLuint, GLint>{m.point, GL_NEAREST}, {m.linear, GL_LINEAR}}) {
        m.gl.SamplerParameteri(s, GL_TEXTURE_MIN_FILTER, f);
        m.gl.SamplerParameteri(s, GL_TEXTURE_MAG_FILTER, f);
        m.gl.SamplerParameteri(s, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        m.gl.SamplerParameteri(s, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    m.frame_tex = m.make_texture(frame_w, frame_h, nullptr);
    if (!m.make_scene_texture(1)) return nullptr;
    return r;
}

void GlRenderer::draw_scene(const Scene& viewed) {
    impl->draw_scene(viewed);
    impl->forget_freed();
}

void GlRenderer::upload_frame(const uint8_t* bgr) {
    Impl& m = *impl;
    const size_t w = size_t(m.frame_w), h = size_t(m.frame_h);
    m.rows.resize(w * h * 4);
    for (size_t y = 0; y < h; ++y) {  // bottom row first, the GL texture convention used here
        const uint8_t* src = bgr + (h - 1 - y) * w * 3;
        uint8_t* dst = m.rows.data() + y * w * 4;
        for (size_t x = 0; x < w; ++x) {
            dst[x * 4] = src[x * 3 + 2];
            dst[x * 4 + 1] = src[x * 3 + 1];
            dst[x * 4 + 2] = src[x * 3];
            dst[x * 4 + 3] = 255;
        }
    }
    m.gl.BindTexture(GL_TEXTURE_2D, m.frame_tex);
    m.gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    m.gl.TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, m.frame_w, m.frame_h, GL_RGBA, GL_UNSIGNED_BYTE, m.rows.data());
    m.source = m.frame_tex;
}

void GlRenderer::present(int back_w, int back_h) { impl->present(back_w, back_h); }

void GlRenderer::overlay(const std::shared_ptr<Image>& image, float cx, float cy, float w, float h, float alpha, int back_w, int back_h) {
    impl->overlay(image, cx, cy, w, h, alpha, back_w, back_h);
}

bool GlRenderer::read_scene(std::vector<uint8_t>& rgb) {
    if (impl->scale != 1) return false;
    int w = 0, h = 0;
    return impl->read(rgb, w, h);
}

bool GlRenderer::read_scene_scaled(std::vector<uint8_t>& rgb, int& w, int& h) { return impl->read(rgb, w, h); }

bool GlRenderer::read_window(std::vector<uint8_t>& rgb, int w, int h) { return impl->read_fbo(0, rgb, w, h); }

size_t GlRenderer::take_uploaded_bytes() {
    size_t n = impl->uploaded;
    impl->uploaded = 0;
    return n;
}

void GlRenderer::set_filter(int mode) { impl->filter = mode; }
void GlRenderer::set_aspect(int mode) { impl->aspect = mode; }
void GlRenderer::set_tone(float brightness, float gamma) {
    impl->brightness = brightness;
    impl->gamma = gamma;
}
void GlRenderer::set_render_scale(int k) { impl->render_scale = k; }
void GlRenderer::render_size(int& w, int& h) const {
    const int k = impl->scale > 0 ? impl->scale : 1;
    w = impl->frame_w * k;
    h = impl->frame_h * k;
}

}  // namespace amg
