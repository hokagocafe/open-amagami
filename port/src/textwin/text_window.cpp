// See text_window.hpp. A second SDL window with its own ImGui context and a software renderer (so the game's OpenGL
// context is never touched): a read-only pane with the live text above a read-only pane with the history. The game
// thread only pushes strings into a mutex-protected queue; the main thread drains it in pump().
#include <cstdio>
#include "text_window.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <deque>
#include <memory>
#include <map>
#include <mutex>
#include <string>

#include "imgui.h"
#include "imgui_internal.h"
#include "backends/imgui_impl_sdl3.h"
#include "backends/imgui_impl_sdlrenderer3.h"
#include "text_extract.hpp"

namespace amg::textwin {

namespace {

constexpr size_t MAX_ENTRIES = 300;

struct Msg {
    bool live;
    std::string text;
    VoiceRef voice;     // history only: the line played while this text was on screen
    uint64_t page = 0;  // history only: the text it came from (the pieces of one text make one entry)
};

struct Entry {
    std::string text;
    VoiceRef voice;
    uint64_t page = 0;
    std::string wrapped;  // `text` wrapped at `wrapped_w` (kept while the width stays)
    float wrapped_w = -1.0f;
};

// --- shared with the game thread -------------------------------------------------------------------------------------
std::mutex g_mutex;
std::deque<Msg> g_queue;
std::atomic<bool> g_started{false};
std::unique_ptr<TextTracker> g_tracker;
Hooks g_hooks;
// Game thread only: the voice lines started lately, by serial (the tracker's marks carry the serial).
std::map<uint64_t, VoiceRef> g_voices;
uint64_t g_seen_serial = 0;

// --- main thread only ------------------------------------------------------------------------------------------------
SDL_Window* g_window = nullptr;
SDL_Renderer* g_renderer = nullptr;
ImGuiContext* g_context = nullptr;
bool g_failed = false, g_visible = true, g_top = true, g_dirty = true;
bool g_history = false;  // the history pane under the live text (Options > Show history; off: only the text on screen)
std::string g_live;
std::deque<Entry> g_entries;
std::string g_filter;  // the history's search box
std::string g_selection;  // the last selection made in either pane, without the soft line breaks
Uint64 g_last_frame = 0;
float g_scale = 1.0f;
void (*g_set_clipboard)(ImGuiContext*, const char*) = nullptr;

void push(bool live, const std::string& text, uint64_t voice = 0) {
    VoiceRef ref;
    if (auto it = g_voices.find(voice); voice && it != g_voices.end()) ref = it->second;
    std::lock_guard<std::mutex> lk(g_mutex);
    if (live && !g_queue.empty() && g_queue.back().live) g_queue.back().text = text;  // only the newest live text matters
    else g_queue.push_back({live, text, ref, live || !g_tracker ? 0 : g_tracker->page()});
}

// Case-insensitive for ASCII; the rest (Japanese) as it is.
bool contains(const std::string& text, const std::string& needle) {
    if (needle.empty()) return true;
    auto low = [](unsigned char c) { return c < 128 ? char(std::tolower(c)) : char(c); };
    return std::search(text.begin(), text.end(), needle.begin(), needle.end(),
                       [&](char a, char b) { return low((unsigned char)a) == low((unsigned char)b); }) != text.end();
}

std::string setting(const char* key) { return g_hooks.read_setting ? g_hooks.read_setting(key) : ""; }

int number(const char* key, int fallback) {
    const std::string v = setting(key);
    char* end = nullptr;
    const long n = std::strtol(v.c_str(), &end, 10);
    return v.empty() || *end ? fallback : int(n);
}

// Soft breaks (the pane's wrapping) are "\r\n"; ImGui draws no '\r', and they are taken out again for copying.
std::string unwrap(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r' && i + 1 < s.size() && s[i + 1] == '\n') {
            ++i;
            continue;
        }
        out += s[i];
    }
    return out;
}

// Breaks lines to `width` pixels at any character (Japanese has no spaces), with "\r\n".
std::string wrap(const std::string& s, float width) {
    std::string out;
    out.reserve(s.size() + s.size() / 16);
    float x = 0.0f;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        const size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (s[i] == '\n') {
            out += '\n';
            x = 0.0f;
            ++i;
            continue;
        }
        const float w = ImGui::CalcTextSize(s.c_str() + i, s.c_str() + std::min(s.size(), i + len)).x;
        if (x > 0.0f && x + w > width) {
            out += "\r\n";
            x = 0.0f;
        }
        out.append(s, i, len);
        x += w;
        i += len;
    }
    return out;
}

void set_clipboard(const std::string& text) {
    if (!text.empty()) SDL_SetClipboardText(text.c_str());
}

std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out += char(c);
        else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

// The selection, else the live text; opened in jisho.org (half-width letters and digits, line breaks as spaces).
void look_up() {
    std::string q = to_halfwidth(g_selection.empty() ? g_live : g_selection);
    for (char& c : q)
        if (c == '\n' || c == '\r') c = ' ';
    if (q.empty()) return;
    SDL_OpenURL(("https://jisho.org/search/" + url_encode(q)).c_str());
}

void remember_place() {
    if (!g_window || !g_hooks.write_setting || (SDL_GetWindowFlags(g_window) & SDL_WINDOW_MINIMIZED)) return;
    int x = 0, y = 0, w = 0, h = 0;
    SDL_GetWindowSize(g_window, &w, &h);
    if (SDL_GetWindowPosition(g_window, &x, &y)) {  // Wayland tells no position
        g_hooks.write_setting("textwin_x", std::to_string(x));
        g_hooks.write_setting("textwin_y", std::to_string(y));
    }
    g_hooks.write_setting("textwin_w", std::to_string(w));
    g_hooks.write_setting("textwin_h", std::to_string(h));
}

std::string find_font() {
    if (const char* e = std::getenv("AMG_TEXTWIN_FONT"); e && *e) return e;
    for (const char* f : {"C:/Windows/Fonts/YuGothM.ttc", "C:/Windows/Fonts/meiryo.ttc", "C:/Windows/Fonts/msgothic.ttc",
                          "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
                          "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc", "/usr/share/fonts/noto-cjk/NotoSansCJKjp-Regular.otf"}) {
        SDL_PathInfo info;
        if (SDL_GetPathInfo(f, &info)) return f;
    }
    return "";
}

void make_window() {
    g_failed = true;
    const int w = std::max(240, number("textwin_w", 520)), h = std::max(240, number("textwin_h", 640));
    g_top = setting("textwin_top") != "off";
    g_history = setting("textwin_history") == "on";
    const SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (g_top ? SDL_WINDOW_ALWAYS_ON_TOP : 0);
    SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");  // the game keeps the focus
    g_window = SDL_CreateWindow("Text", w, h, flags);
    SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
    if (!g_window) {
        SDL_Log("text window: %s", SDL_GetError());
        return;
    }
    const int x = number("textwin_x", -100000), y = number("textwin_y", -100000);
    if (x != -100000 && y != -100000) {
        const SDL_Point at{x + 20, y + 20};
        if (SDL_GetDisplayForPoint(&at)) SDL_SetWindowPosition(g_window, x, y);  // a place on no screen any more is dropped
    }
    // A plain window surface: SDL would otherwise back it with an OpenGL context of its own, which leaves the game's
    // context unbound (seen on X11: the game's window froze and this one showed a stretched corner).
    SDL_SetHint(SDL_HINT_FRAMEBUFFER_ACCELERATION, "0");
    g_renderer = SDL_CreateRenderer(g_window, "software");
    if (!g_renderer) {
        SDL_Log("text window renderer: %s", SDL_GetError());
        SDL_DestroyWindow(g_window);
        g_window = nullptr;
        return;
    }
    ImGuiContext* previous = ImGui::GetCurrentContext();
    g_context = ImGui::CreateContext();
    ImGui::SetCurrentContext(g_context);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    g_scale = SDL_GetWindowDisplayScale(g_window);
    if (g_scale <= 0.0f) g_scale = 1.0f;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().ScaleAllSizes(g_scale);
    const std::string font = find_font();
    if (!font.empty()) io.Fonts->AddFontFromFileTTF(font.c_str(), 20.0f * g_scale);
    ImGui_ImplSDL3_InitForSDLRenderer(g_window, g_renderer);
    ImGui_ImplSDLRenderer3_Init(g_renderer);
    // Copying from a pane leaves out the soft line breaks.
    ImGuiPlatformIO& pio = ImGui::GetPlatformIO();
    g_set_clipboard = pio.Platform_SetClipboardTextFn;
    pio.Platform_SetClipboardTextFn = [](ImGuiContext* ctx, const char* text) {
        if (g_set_clipboard) g_set_clipboard(ctx, unwrap(text ? text : "").c_str());
    };
    ImGui::SetCurrentContext(previous);
    g_failed = false;
}

void drain() {
    std::deque<Msg> batch;
    {
        std::lock_guard<std::mutex> lk(g_mutex);
        batch.swap(g_queue);
    }
    for (Msg& m : batch) {
        if (m.live) {
            g_live = std::move(m.text);
        } else {
            if (!g_entries.empty() && m.page && g_entries.back().page == m.page && g_entries.back().voice.serial == m.voice.serial) {
                Entry& e = g_entries.back();
                e.text += "\n" + m.text;
                e.wrapped_w = -1.0f;
                g_dirty = true;
                continue;
            }
            if (std::getenv("AMG_TEXTWIN_LOG"))  // test aid: each new entry and its voice
                std::fprintf(stderr, "TEXTWIN entry page=%llu voice=%d:%d %s\n", (unsigned long long)m.page,
                             m.voice.serial ? m.voice.device : -1, m.voice.number, m.text.substr(0, m.text.find('\n')).c_str());
            g_entries.push_back({std::move(m.text), m.voice, m.page});
            if (g_entries.size() > MAX_ENTRIES) g_entries.pop_front();
        }
        g_dirty = true;
    }
}

// A read-only pane that wraps to its width; its selection, when there is one, becomes g_selection.
void pane(const char* id, const std::string& text, ImVec2 size) {
    static std::string buf;
    buf = wrap(text, size.x - ImGui::GetStyle().FramePadding.x * 2 - ImGui::GetStyle().ScrollbarSize - 4.0f * g_scale);
    ImGui::InputTextMultiline(id, buf.data(), buf.size() + 1, size, ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_NoUndoRedo);
    if (ImGuiInputTextState* st = ImGui::GetInputTextState(ImGui::GetItemID()); st && st->HasSelection()) {
        const int a = std::clamp(st->GetSelectionStart(), 0, int(buf.size())), b = std::clamp(st->GetSelectionEnd(), 0, int(buf.size()));
        g_selection = unwrap(buf.substr(size_t(std::min(a, b)), size_t(std::abs(b - a))));
    }
}

void end_frame(ImGuiContext* previous, bool lookup);

void frame() {
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_context);
    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::Begin("##text", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoSavedSettings);
    bool lookup = false;
    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu("Options")) {
            if (ImGui::MenuItem("Always on top", nullptr, g_top)) {
                g_top = !g_top;
                SDL_SetWindowAlwaysOnTop(g_window, g_top);
                if (g_hooks.write_setting) g_hooks.write_setting("textwin_top", g_top ? "on" : "off");
            }
            if (ImGui::MenuItem("Show history", nullptr, g_history)) {
                g_history = !g_history;
                if (g_hooks.write_setting) g_hooks.write_setting("textwin_history", g_history ? "on" : "off");
            }
            if (ImGui::MenuItem("Copy current text", "F6")) set_clipboard(g_live);
            if (ImGui::MenuItem("Clear history")) g_entries.clear();
            ImGui::EndMenu();
        }
        if (ImGui::MenuItem("Look up (Ctrl+L)")) lookup = true;
        ImGui::EndMenuBar();
    }
    if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_L)) lookup = true;
    const float avail = ImGui::GetContentRegionAvail().y, width = ImGui::GetContentRegionAvail().x;
    if (!g_history) {
        pane("##live", g_live, ImVec2(width, avail));
        end_frame(previous, lookup);
        return;
    }
    const float live_h = std::max(80.0f * g_scale, avail * 0.3f);
    pane("##live", g_live, ImVec2(width, live_h));
    ImGui::TextDisabled("History");
    ImGui::SameLine();
    {
        static char find[128] = "";
        ImGui::SetNextItemWidth(std::min(260.0f * g_scale, width * 0.5f));
        if (ImGui::InputTextWithHint("##find", "Search (Ctrl+F)", find, sizeof find)) g_filter = find;
        if (ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F)) ImGui::SetKeyboardFocusHere(-1);
    }
    const float history_h = ImGui::GetContentRegionAvail().y;
    // One read-only pane per line, each with a button that plays its voice again; follows the newest line unless the
    // reader scrolled up or is searching.
    ImGui::BeginChild("##hc", ImVec2(width, history_h), ImGuiChildFlags_None, ImGuiWindowFlags_None);
    const float line = ImGui::GetTextLineHeight();
    const bool at_end = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - line;
    const float button_w = ImGui::GetFrameHeight();
    const float text_w = width - ImGui::GetStyle().ScrollbarSize - button_w - ImGui::GetStyle().ItemSpacing.x - 12.0f * g_scale;
    int shown = 0;
    for (size_t i = 0; i < g_entries.size(); ++i) {
        Entry& e = g_entries[i];
        if (!contains(e.text, g_filter)) continue;
        ++shown;
        ImGui::PushID(int(i));
        if (e.voice.serial && g_hooks.replay_voice) {
            if (ImGui::Button(">", ImVec2(button_w, 0))) g_hooks.replay_voice(e.voice);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Play the voice again");
        } else {
            ImGui::Dummy(ImVec2(button_w, button_w));
        }
        ImGui::SameLine();
        if (e.wrapped_w != text_w) {
            e.wrapped = wrap(e.text, text_w - ImGui::GetStyle().FramePadding.x * 2);
            e.wrapped_w = text_w;
        }
        int lines = 1;
        for (char c : e.wrapped) lines += c == '\n';
        const float h = lines * line + ImGui::GetStyle().FramePadding.y * 2;
        ImGui::InputTextMultiline("##e", e.wrapped.data(), e.wrapped.size() + 1, ImVec2(text_w, h),
                                  ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_NoUndoRedo | ImGuiInputTextFlags_NoHorizontalScroll);
        if (ImGuiInputTextState* st = ImGui::GetInputTextState(ImGui::GetItemID()); st && st->HasSelection()) {
            const int a = std::clamp(st->GetSelectionStart(), 0, int(e.wrapped.size())), b = std::clamp(st->GetSelectionEnd(), 0, int(e.wrapped.size()));
            g_selection = unwrap(e.wrapped.substr(size_t(std::min(a, b)), size_t(std::abs(b - a))));
        }
        ImGui::PopID();
    }
    if (!g_filter.empty() && shown == 0) ImGui::TextDisabled("No line contains that.");
    if (at_end && g_filter.empty()) ImGui::SetScrollHereY(1.0f);
    ImGui::EndChild();
    end_frame(previous, lookup);
}

void end_frame(ImGuiContext* previous, bool lookup) {
    ImGui::End();
    ImGui::Render();
    SDL_SetRenderDrawColor(g_renderer, 20, 20, 24, 255);
    SDL_RenderClear(g_renderer);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), g_renderer);
    if (const char* shot = std::getenv("AMG_TEXTWIN_SHOT"); shot && *shot) {  // test aid: the window as drawn, as a BMP
        if (SDL_Surface* px = SDL_RenderReadPixels(g_renderer, nullptr)) {
            SDL_SaveBMP(px, shot);
            SDL_DestroySurface(px);
        }
    }
    SDL_RenderPresent(g_renderer);
    ImGui::SetCurrentContext(previous);
    if (lookup) look_up();
}

}  // namespace

bool wanted(const Hooks& hooks) {
    const char* e = std::getenv("AMG_TEXT_WINDOW");
    if (e && std::string(e) == "1") return true;
    return hooks.read_setting && hooks.read_setting("textwin") == "on";
}

void start(const Hooks& hooks) {
    if (g_started) return;
    g_hooks = hooks;
    g_tracker = std::make_unique<TextTracker>();
    g_tracker->live = [](const std::string& t) { push(true, t); };
    g_tracker->history_tagged = [](const std::string& t, uint64_t voice) { push(false, t, voice); };
    g_started = true;  // last: pump() on the main thread reads the hooks once it sees this
}

void feed(const Scene& scene, int64_t tick) {
    if (!g_tracker) return;
    // A voice line that starts marks the text that shows next as its own (TextTracker::mark).
    const VoiceRef now = g_hooks.last_voice ? g_hooks.last_voice() : VoiceRef{};
    if (now.serial > g_seen_serial) {
        g_voices[now.serial] = now;
        while (g_voices.size() > 64) g_voices.erase(g_voices.begin());
        g_tracker->mark(now.serial, tick);
        if (std::getenv("AMG_TEXTWIN_LOG")) std::fprintf(stderr, "TEXTWIN tick=%lld voice %d:%d\n", (long long)tick, now.device, now.number);
    }
    g_seen_serial = now.serial;
    g_tracker->feed(scene, tick);
}

namespace {
// The game's OpenGL context stays current across anything this window does.
struct KeepGl {
    SDL_Window* window = SDL_GL_GetCurrentWindow();
    SDL_GLContext context = SDL_GL_GetCurrentContext();
    ~KeepGl() {
        if (window && context && (SDL_GL_GetCurrentContext() != context || SDL_GL_GetCurrentWindow() != window)) SDL_GL_MakeCurrent(window, context);
    }
};
}  // namespace

void pump() {
    if (!g_started || g_failed) return;
    KeepGl keep;
    if (!g_window) make_window();
    if (!g_window) return;
    drain();
    if (!g_visible || (SDL_GetWindowFlags(g_window) & SDL_WINDOW_MINIMIZED)) return;
    // Drawn on a change, and a few times a second anyway (the cursor, a scroll in progress); the game is not slowed.
    const Uint64 now = SDL_GetTicks();
    if (!g_dirty && now - g_last_frame < 100) return;
    if (now - g_last_frame < 16) return;
    g_last_frame = now;
    g_dirty = false;
    frame();
}

bool event(const SDL_Event& ev) {
    if (!g_window) return false;
    SDL_Window* w = SDL_GetWindowFromEvent(&ev);
    if (w != g_window) return false;
    if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {  // hides; the game goes on
        remember_place();
        SDL_HideWindow(g_window);
        g_visible = false;
        return true;
    }
    if (ev.type == SDL_EVENT_WINDOW_MOVED || ev.type == SDL_EVENT_WINDOW_RESIZED) remember_place();
    ImGuiContext* previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(g_context);
    ImGui_ImplSDL3_ProcessEvent(&ev);
    ImGui::SetCurrentContext(previous);
    g_dirty = true;
    return true;
}

void hotkey(unsigned vk) {
    if (vk == 0x75) set_clipboard(g_live);
    if (vk == 0x76 && g_window) {
        g_visible = !g_visible;
        if (g_visible) {
            SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");
            SDL_ShowWindow(g_window);
            SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
            g_dirty = true;
        } else {
            remember_place();
            SDL_HideWindow(g_window);
        }
    }
}

void stop() { remember_place(); }

}  // namespace amg::textwin
