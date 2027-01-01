// The playable front end on SDL3 and OpenGL (D-059, LX-13): the game's window, keyboard, mouse, pads and sound, with nothing
// of one operating system. It runs the same machine as win_main.cpp (whose platform-neutral parts are copied here until LX-16
// removes that file): the machine on its own thread, the scene drawn by GlRenderer on the main thread, which owns the window
// and its GL context. Not here yet: the launcher (LX-14), the updater, shortcuts and the F8 settings window (LX-15).

#include <SDL3/SDL.h>
#ifdef __ANDROID__
#include <SDL3/SDL_main.h>  // main() is called by SDL's activity
#ifdef __ANDROID__
#include <jni.h>
#endif
#endif

#include <csignal>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <tuple>
#include <vector>

#include "audio.hpp"
#include "cursor_art.hpp"
#include "data_check.hpp"
#include "datapath.hpp"
#include "dialog.hpp"
#include "game_import.hpp"
#include "launcher_amagami.hpp"
#include "launcher_cli.hpp"
#include "launcher_portable.hpp"
#include "launcher_sdl.hpp"
#include "shortcut.hpp"
#include "updater.hpp"
#include "gfx.hpp"
#include "imgui.h"
#include "third_party/stb/stb_image.h"
#include "textwin/text_window.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>
#else
#include <dlfcn.h>
#endif
#include "gl_renderer.hpp"
#include "input.hpp"
#include "menu_pointer.hpp"
#include "mouse_menus.hpp"
#include "paths.hpp"
#include "port_settings.hpp"
#include "skins.hpp"
#include "ui_text.hpp"
#include "vm.hpp"

using namespace amg;

namespace {
void set_env(const char* name, const char* value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    setenv(name, value, 1);
#endif
}

#ifdef _WIN32
// Windows 10 and 11 slow down background processes ("EcoQoS") and ignore their timer resolution: a game that paces itself at
// 60 Hz opts out of both, or it runs slowly whenever its window has no focus (win_main.cpp did the same).
void opt_out_of_throttling(bool whole_process) {
    struct State {
        ULONG Version, ControlMask, StateMask;
    } state = {1, 0x1 | 0x4, 0};
    if (whole_process) {
        SetProcessInformation(GetCurrentProcess(), static_cast<PROCESS_INFORMATION_CLASS>(4), &state, sizeof state);
    } else {
        state.ControlMask = 0x1;
        SetThreadInformation(GetCurrentThread(), static_cast<THREAD_INFORMATION_CLASS>(3), &state, sizeof state);
    }
}
#endif

// The game's own icon (`sce_sys/icon0.png` of the player's copy) on the window.
void set_game_icon(SDL_Window* window, const std::string& root) {
    std::error_code ec;
    const std::filesystem::path png = std::filesystem::u8path(root) / "sce_sys" / "icon0.png";
    if (!std::filesystem::exists(png, ec)) return;
    int w = 0, h = 0, n = 0;
    unsigned char* rgba = stbi_load(png.u8string().c_str(), &w, &h, &n, 4);
    if (!rgba) return;
    if (SDL_Surface* icon = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, rgba, w * 4)) {
        SDL_SetWindowIcon(window, icon);
        SDL_DestroySurface(icon);
    }
    stbi_image_free(rgba);
}
}  // namespace

namespace {

std::atomic<bool> quit{false};
std::atomic<bool> shot_request{false};  // F9: build/shot.png and its object list
std::atomic<bool> turbo{false};
std::atomic<int> g_ff_speed{0};       // fast forward: 0 as fast as possible, else that many times the normal rate
std::atomic<int> g_cursor_idle_ms{3000};  // the cursor hides after this long without mouse motion (0: never)
std::atomic<bool> g_ff_toggle{false};  // Tab turns fast forward on and off instead of being held
std::atomic<bool> g_background{false};  // Android: another app is in front or the screen is off, the machine waits
std::atomic<bool> g_paused{false};  // F8: the options are open over the game, the machine waits         // Tab held: the game runs unpaced (testing)
std::atomic<int> held{0}, pad_held{0}, menu_held{0};
std::array<int, 4> pad_axes{};
std::atomic<int> mouse_down{0}, mouse_x{0}, mouse_y{0}, mouse_wheel{0};
std::atomic<bool> mouse_cancelled{false}, mouse_right_click{false}, mouse_mode{false}, menu_on_screen{false};
std::atomic<bool> cursor_art_new{false}, hide_cursor_request{false}, settings_changed{true};
std::atomic<int> g_client_w{960}, g_client_h{544}, g_aspect{0};
std::atomic<bool> g_show_fps{false};
std::atomic<long long> latest_tick{0};
std::atomic<VM*> g_vm{nullptr};
std::string g_save_dir;

// --- config.ini ----------------------------------------------------------------------------------
std::string config_file() {
    const std::string path = paths::config_file();
    if (path.empty()) return "";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::u8path(path).parent_path(), ec);
    return path;
}

std::string read_raw_setting(const std::string& key);

// The remembered game folder, when it is not on this system (a playing folder shared by the Windows and the Linux
// program, a C:\ path read on Linux or a /home path on Windows) and the program's own copy is there: that copy.
std::string read_setting(const std::string& key) {
    std::string v = read_raw_setting(key);
    if (key == "root" && !v.empty()) {
        std::error_code ec;
        const std::string own = paths::game_dir();
        if (!std::filesystem::exists(std::filesystem::u8path(v), ec) && !own.empty() && std::filesystem::is_directory(std::filesystem::u8path(own), ec)) v = own;
    }
    return v;
}

std::string read_raw_setting(const std::string& key) {
    std::ifstream f(config_file());
    bool first = true;
    for (std::string line; std::getline(f, line);) {
        if (first && line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
        first = false;
        if (!line.empty() && line.back() == 13) line.pop_back();
        if (line.compare(0, key.size() + 1, key + "=") == 0) return line.substr(key.size() + 1);
    }
    return "";
}

void write_setting(const std::string& key, const std::string& value) {
    const std::string path = config_file();
    if (path.empty()) return;
    std::vector<std::string> keep;
    {
        std::ifstream f(path);
        for (std::string line; std::getline(f, line);) {
            if (!line.empty() && line.back() == 13) line.pop_back();
            if (line.compare(0, key.size() + 1, key + "=") != 0 && !line.empty()) keep.push_back(line);
        }
    }
    std::ofstream out(path, std::ios::trunc);
    for (const auto& l : keep) out << l << "\n";
    out << key << "=" << value << "\n";
}

std::string setting_or_env(const char* env, const char* key) {
    const char* e = std::getenv(env);
    return e ? std::string(e) : read_setting(key);
}

input::Settings input_settings_from(const std::function<std::string(const char*)>& get) {
    input::Settings in;
    const std::string confirm = get("confirm"), fallback = get("fallback"), glyphs = get("glyphs");
    in.confirm = confirm == "south" ? 0 : confirm == "east" ? 1 : -1;
    in.fallback = fallback == "xbox" ? input::Family::Xbox : input::Family::PlayStation;
    in.forced = glyphs == "keyboard" ? 0 : glyphs == "xbox" ? 1 : glyphs == "playstation" ? 2 : -1;
#ifdef __ANDROID__
    if (in.forced < 0) in.forced = 2;  // the touch buttons are the console's
#endif
    return in;
}

// --- Where things are, beside the program or in the source tree ---------------------------------
std::string beside_program(const char* env, std::initializer_list<const char*> rels, bool directory) {
    if (env)
        if (const char* e = std::getenv(env)) return e;
    const std::string dir = paths::exe_dir();
    for (const char* rel : rels) {
        const std::string c = dir + rel;
        std::error_code ec;
        if (directory ? std::filesystem::is_directory(c, ec) : std::filesystem::exists(c, ec)) return c;
    }
    return "";
}


// --- Which game folder to run (win_main.cpp's choose_root and the launcher's actions, on the dialog service) -----------------
using dialog::Buttons;
using dialog::Icon;
using dialog::Reply;

std::string folder_problem(const std::string& root) {
    const std::string problem = check_game_folder(root);
    return problem.empty() ? damaged_files(root) : problem;
}

std::string pick_folder(const std::string& title = ui::tr("Choose the folder of your PS Vita copy of Amagami (the one with AMAGAMI.IMG and SCENARIO.CPK)")) {
    return dialog::pick_folder_sdl(title);
}

// The English fan patch as the language layer `<root>/lang/en/extracted` (win_main.cpp's add_english_patch).
bool add_english_patch(const std::string& root, const std::string& source = "") {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (root.empty()) {
        dialog::show(ui::tr("Choose your game folder first."));
        return false;
    }
    if (known_label(data_file(root, "AMAGAMI.IMG"), "AMAGAMI.IMG").find("English") != std::string::npos) {
        dialog::show(ui::tr("Your game folder already has the English translation built in: nothing to add."));
        return false;
    }
    const std::string picked = source.empty() ? pick_folder(ui::tr("Choose the folder of the English fan patch (Amagami EbKore+ English v1.1)")) : source;
    if (picked.empty()) return false;
    fs::path img, scenario, graph;
    auto try_dir = [&](const fs::path& d) {
        const fs::path g = fs::exists(d / "graph" / "GRAPH.CPK", ec) ? d / "graph" / "GRAPH.CPK" : d / "GRAPH.CPK";
        if (fs::exists(d / "AMAGAMI.IMG", ec) && fs::exists(d / "SCENARIO.CPK", ec) && fs::exists(g, ec)) {
            img = d / "AMAGAMI.IMG";
            scenario = d / "SCENARIO.CPK";
            graph = g;
            return true;
        }
        return false;
    };
    const fs::path base = fs::u8path(picked);
    if (!try_dir(base))
        for (auto it = fs::recursive_directory_iterator(base, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (it.depth() > 4) {
                it.disable_recursion_pending();
                continue;
            }
            if (it->is_directory(ec) && try_dir(it->path())) break;
        }
    if (img.empty()) {
        dialog::show(ui::tr("No AMAGAMI.IMG, SCENARIO.CPK and GRAPH.CPK were found together in that folder. Choose the patch's folder that holds them (for the NoNpDrm release, its \"repatch\" folder)."),
                     Buttons::Ok, Icon::Warning);
        return false;
    }
    const std::string label = known_label(img.u8string(), "AMAGAMI.IMG");
    if (label.find("English") == std::string::npos &&
        dialog::show(ui::tr(label.find("Japanese") != std::string::npos ? "Those are the original Japanese files, not the translation. Add them anyway?"
                                                                       : "Those files are not the English patch this program knows (v1.1). They may be another version. Add them anyway?"),
                     Buttons::YesNo, Icon::Warning, true) != Reply::Yes)
        return false;
    const fs::path dest = fs::u8path(root) / "lang" / "en" / "extracted";
    fs::create_directories(dest / "graph", ec);
    const std::pair<fs::path, fs::path> copies[] = {{img, dest / "AMAGAMI.IMG"}, {scenario, dest / "SCENARIO.CPK"}, {graph, dest / "graph" / "GRAPH.CPK"}};
    for (const auto& [from, to] : copies) {
        fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            dialog::show(ui::fmt("Could not copy {0}:\n{1}", {from.u8string(), ec.message()}), Buttons::Ok, Icon::Error);
            return false;
        }
    }
    write_setting("lang", "en");
    dialog::show(ui::tr("The English translation was added and chosen. You can switch back in Game files, Language."));
    return true;
}

std::string ask_for_copy(std::string candidate) {
    for (;;) {
        if (candidate.empty()) {
            dialog::show(ui::tr("This program needs your own copy of the game: the PS Vita version of Amagami (PCSG00291), already decrypted. Choose its folder next."));
        } else {
            candidate = find_game_root(candidate);
            const std::string problem = folder_problem(candidate);
            if (problem.empty()) return candidate;
            if (dialog::show(ui::fmt("{0}\n\nChoose another folder?", {problem}), Buttons::YesNo, Icon::Warning) != Reply::Yes) return "";
        }
        candidate = pick_folder();
        if (candidate.empty()) return "";
    }
}

std::string import_or_use(const std::string& source) {
    const std::string dest = import_destination();
    if (dest.empty()) return source;
    char gigabytes[32];
    std::snprintf(gigabytes, sizeof gigabytes, "%.1f", double(import_size(source)) / 1e9);
    const Reply answer = dialog::show(ui::fmt("Copy the game into this program's own folder (about {0} GB)? Then you can delete or move your original copy afterwards.\n\nYes: copy it.   No: run it from where it is.", {gigabytes}),
                                      Buttons::YesNoCancel, Icon::Question);
    if (answer == Reply::Cancel) return "";
    if (answer == Reply::No) {
        write_setting("root", source);
        return source;
    }
    const std::string failed = import_game(source, dest);
    if (!failed.empty()) {
        dialog::show(failed, Buttons::Ok, Icon::Error);
        return "";
    }
    write_setting("root", dest);
    write_setting("source", source);
    return dest;
}

std::string choose_root(const std::string& wanted, const std::string& import_from, bool reimport) {
    if (!wanted.empty()) return folder_problem(wanted).empty() ? wanted : ask_for_copy(wanted);
    if (reimport || !import_from.empty()) {
        const std::string source = ask_for_copy(import_from);
        return source.empty() ? "" : import_or_use(source);
    }
    const std::string remembered = read_setting("root");
    if (!remembered.empty() && folder_problem(remembered).empty()) return remembered;
    if (check_game_folder(".").empty()) return ".";
    const std::string source = ask_for_copy("");
    return source.empty() ? "" : import_or_use(source);
}

void fill_project_actions(launcher::ProjectSpec& services) {
    services.choose_folder = [] {
        const std::string source = ask_for_copy("");
        return source.empty() ? std::string() : import_or_use(source);
    };
    services.add_variant = [](const std::string& r, const std::string& from) { return add_english_patch(r, from); };
    services.find_copies = [] {
        auto env = [](const char* name) {
            const char* v = std::getenv(name);
            return v ? std::string(v) : std::string();
        };
        std::vector<std::string> bases;
#ifdef _WIN32
        if (!env("APPDATA").empty()) bases.push_back(env("APPDATA") + "/Vita3K/Vita3K");
        const std::string home = env("USERPROFILE");
#else
        const std::string home = env("HOME");
        if (!home.empty()) bases.push_back(home + "/.local/share/Vita3K/Vita3K");
#endif
        bases.push_back(import_destination());
        if (!home.empty())
            for (const char* sub : {"/Desktop", "/Downloads", "/Documents"}) bases.push_back(home + sub);
        return find_installed_copies(bases, read_setting("root"));
    };
    services.use_copy = [](const std::string& folder) {
        const std::string source = find_game_root(folder);
        const std::string problem = folder_problem(source);
        if (!problem.empty()) {
            dialog::show(problem, Buttons::Ok, Icon::Warning);
            return std::string();
        }
        return import_or_use(source);
    };
}


int virtual_key(SDL_Keycode k);  // below

// The Controls tab of the SDL launcher (launcher_spec.hpp's draw_controls): every game button with its key and its pad button;
// clicking one waits for a key or a pad button (Esc keeps the old one). The Win32 Controls window's rules (launcher_dialogs.cpp).
void draw_controls(float s) {
    static int waiting_key = -1, waiting_pad = -1;
    static std::string note;
    static std::vector<Uint8> was;
    int count = 0;
    const input::GameButton* buttons = input::game_buttons(&count);
    int n = 0;
    const bool* keys = SDL_GetKeyboardState(&n);
    if (int(was.size()) != n) was.assign(size_t(n), 0);
    if (waiting_key >= 0) {
        for (int sc = 0; sc < n; ++sc) {
            if (!keys[sc] || was[size_t(sc)]) continue;
            const int vk = virtual_key(SDL_GetKeyFromScancode(SDL_Scancode(sc), SDL_KMOD_NONE, false));
            if (!vk) continue;
            const int row = waiting_key;
            waiting_key = -1;
            note.clear();
            if (vk == 0x1B) break;
            if (input::reserved_key(vk)) {
                note = ui::fmt("{0} belongs to the window (Esc quits, F8 settings, F9 screenshot, F10 dump, F11 full screen).", {ui::tr(input::key_name(vk))});
                break;
            }
            int other = -1;
            for (int i = 0; i < count; ++i)
                if (i != row && input::key_of(buttons[i].mask) == vk) other = i;
            if (other >= 0) {
                note = ui::fmt("{0} is already {1}. Give that one another key first.", {ui::tr(input::key_name(vk)), ui::tr(buttons[other].label)});
            } else {
                write_setting(std::string("key_") + buttons[row].name, std::to_string(vk));
                input::load_keys([](const std::string& k) { return read_setting(k); });
            }
            break;
        }
    }
    for (int sc = 0; sc < n; ++sc) was[size_t(sc)] = keys[sc];
    if (waiting_pad >= 0) {
        const int source = input::take_pad_press();
        if (source >= 0) {
            write_setting(std::string("pad_") + buttons[waiting_pad].name, input::pad_source_name(source));
            input::load_pad_buttons([](const std::string& k) { return read_setting(k); });
            waiting_pad = -1;
            note.clear();
        } else if (keys[SDL_SCANCODE_ESCAPE]) {
            waiting_pad = -1;
            note.clear();
        }
    }
    if (ImGui::BeginTable("controls", 3, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn(ui::tr("Button").c_str(), 0, 180.f * s);
        ImGui::TableSetupColumn(ui::tr("Key").c_str(), 0, 130.f * s);
        ImGui::TableSetupColumn(ui::tr("Pad").c_str(), 0, 170.f * s);
        ImGui::TableNextRow();
        for (const char* h : {"Button", "Key", "Pad"}) {
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", ui::tr(h).c_str());
        }
        for (int i = 0; i < count; ++i) {
            ImGui::PushID(i);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(ui::tr(buttons[i].label).c_str());
            ImGui::TableNextColumn();
            const std::string key = waiting_key == i ? "..." : ui::tr(input::key_name(input::key_of(buttons[i].mask)));
            if (ImGui::Button((key + "##k").c_str(), ImVec2(120.f * s, 0))) {
                waiting_key = i;
                waiting_pad = -1;
                note = ui::tr("Press the key for this button (Esc: keep the old one).");
            }
            ImGui::TableNextColumn();
            const int src = input::pad_source(i);
            const std::string pad = waiting_pad == i ? "..." : src >= 0 ? ui::tr(input::pad_source_label(src)) : ui::tr("automatic");
            if (ImGui::Button((pad + "##p").c_str(), ImVec2(160.f * s, 0))) {
                if (!input::active()) input::init(input::settings());
                input::take_pad_press();  // what is held now does not count
                waiting_pad = i;
                waiting_key = -1;
                note = ui::tr("Press the button of your pad for this one (Esc: keep the old one).");
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (ImGui::Button(ui::tr("Default keys").c_str())) {
        for (int i = 0; i < count; ++i) {
            write_setting(std::string("key_") + buttons[i].name, "");
            write_setting(std::string("pad_") + buttons[i].name, "");
        }
        input::load_keys([](const std::string& k) { return read_setting(k); });
        input::load_pad_buttons([](const std::string& k) { return read_setting(k); });
        waiting_key = waiting_pad = -1;
        note = ui::tr("The default keys are back.");
    }
    if (!note.empty()) ImGui::TextWrapped("%s", note.c_str());
}

launcher::ProjectSpec make_spec() {
    launcher::ProjectSpec spec;
    launcher::fill_amagami_spec(spec, [](const std::string& key) { return read_setting(key); },
                                [](const std::string& key, const std::string& value) { write_setting(key, value); });
    fill_project_actions(spec);
    spec.draw_controls = draw_controls;
    return spec;
}

// --- The letterbox, as the presenter places the picture ------------------------------------------
struct Viewport {
    int x, y, width, height;
};

Viewport fitted_viewport(int cw, int ch) {
    int width = cw, height = ch;
    const int mode = g_aspect.load();
    if (mode == 1) {
        if (width * SCREEN_H < height * SCREEN_W) width = height * SCREEN_W / SCREEN_H;
        else height = width * SCREEN_H / SCREEN_W;
    } else if (mode != 2) {
        if (width * SCREEN_H > height * SCREEN_W) width = height * SCREEN_W / SCREEN_H;
        else height = width * SCREEN_H / SCREEN_W;
        if (mode == 3 && width >= SCREEN_W && height >= SCREEN_H) {
            const int k = std::min(width / SCREEN_W, height / SCREEN_H);
            width = k * SCREEN_W;
            height = k * SCREEN_H;
        }
    }
    return {(cw - width) / 2, (ch - height) / 2, width, height};
}

bool contains(const Viewport& v, int x, int y) { return x >= v.x && x < v.x + v.width && y >= v.y && y < v.y + v.height; }

// --- Keys: SDL's key codes to the Windows virtual-key codes the bindings are stored in (input.hpp) --
int virtual_key(SDL_Keycode k) {
    if (k >= SDLK_A && k <= SDLK_Z) return 'A' + int(k - SDLK_A);
    if (k >= SDLK_0 && k <= SDLK_9) return '0' + int(k - SDLK_0);
    if (k >= SDLK_F1 && k <= SDLK_F12) return 0x70 + int(k - SDLK_F1);
    if (k >= SDLK_KP_1 && k <= SDLK_KP_9) return 0x61 + int(k - SDLK_KP_1);
    switch (k) {
        case SDLK_KP_0: return 0x60;
        case SDLK_UP: return 0x26;
        case SDLK_DOWN: return 0x28;
        case SDLK_LEFT: return 0x25;
        case SDLK_RIGHT: return 0x27;
        case SDLK_RETURN: case SDLK_KP_ENTER: return 0x0D;
        case SDLK_BACKSPACE: return 0x08;
        case SDLK_TAB: return 0x09;
        case SDLK_SPACE: return 0x20;
        case SDLK_ESCAPE: return 0x1B;
        case SDLK_LSHIFT: case SDLK_RSHIFT: return 0x10;
        case SDLK_LCTRL: case SDLK_RCTRL: return 0x11;
        case SDLK_LALT: case SDLK_RALT: return 0x12;
        case SDLK_INSERT: return 0x2D;
        case SDLK_DELETE: return 0x2E;
        case SDLK_HOME: return 0x24;
        case SDLK_END: return 0x23;
        case SDLK_PAGEUP: return 0x21;
        case SDLK_PAGEDOWN: return 0x22;
        default: return 0;
    }
}

// --- Sound: one frame of sound per script frame is queued; SDL's device only plays the queue (as win_main.cpp) --
std::mutex g_sound_mutex;
std::deque<int16_t> g_sound;
constexpr size_t CUSHION_MIN = size_t(AUDIO_RATE) * 2 * 50 / 1000, CUSHION_MAX = size_t(AUDIO_RATE) * 2 * 150 / 1000,
                 CUSHION_STEP = size_t(AUDIO_RATE) * 2 * 30 / 1000;
std::atomic<size_t> g_target{CUSHION_MIN};
std::atomic<bool> g_hidden{false};
std::atomic<long long> g_borrowed{0};
bool g_sound_started = false;

void queue_sound(const int16_t* samples, size_t count) {
    std::lock_guard<std::mutex> lk(g_sound_mutex);
    g_sound_started = true;
    g_sound.insert(g_sound.end(), samples, samples + count);
    const size_t limit = size_t(AUDIO_RATE / 4) * 2;
    while (g_sound.size() > limit) g_sound.pop_front();
}

size_t queued_sound() {
    std::lock_guard<std::mutex> lk(g_sound_mutex);
    return g_sound.size();
}

void SDLCALL feed_device(void*, SDL_AudioStream* stream, int additional, int) {
    if (additional <= 0) return;
    std::vector<int16_t> out(size_t(additional) / 2);
    {
        std::lock_guard<std::mutex> lk(g_sound_mutex);
        const size_t n = std::min(out.size(), g_sound.size());
        std::copy(g_sound.begin(), g_sound.begin() + std::ptrdiff_t(n), out.begin());
        g_sound.erase(g_sound.begin(), g_sound.begin() + std::ptrdiff_t(n));
        if (n < out.size() && g_sound_started && !g_paused && !g_background) {
            static const bool report = std::getenv("AMG_PROFILE") != nullptr;  // each time the device ran dry (tools/tour.py)
            if (report) std::fprintf(stderr, "UNDERRUN %zu of %zu samples, cushion %zu at frame %lld\n", n, out.size(), g_target.load(), latest_tick.load());
            g_target = std::min(CUSHION_MAX, g_target.load() + CUSHION_STEP);
        }
    }
    SDL_PutAudioStreamData(stream, out.data(), int(out.size() * 2));
}

void open_sound_device() {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return;  // no sound device: play silently
    SDL_AudioSpec spec{SDL_AUDIO_S16, 2, AUDIO_RATE};
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "1024");
    SDL_AudioStream* s = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed_device, nullptr);
    if (s) SDL_ResumeAudioStreamDevice(s);
}

// --- What the machine hands to the drawing: the newest scene ----------------------------------------
std::mutex scene_mutex;
std::condition_variable scene_ready;
std::shared_ptr<const Scene> pending_scene;

void publish(std::shared_ptr<const Scene> scene) {
    {
        std::lock_guard<std::mutex> lk(scene_mutex);
        pending_scene = std::move(scene);
    }
    scene_ready.notify_one();
}

std::vector<std::tuple<long long, long long, int>> script_presses;  // AMG_PRESSES (as win_main.cpp)
int scripted_buttons() {
    int mask = 0;
    const long long t = latest_tick.load();
    for (auto& p : script_presses)
        if (t >= std::get<0>(p) && t <= std::get<1>(p)) mask |= std::get<2>(p);
    return mask;
}

Skins g_skins;

// --- Touch (docs/technical/android-design.md) -------------------------------------------------------
// The game is driven as with the mouse: a tap is a click, a second finger the right click, a vertical drag the wheel, a
// horizontal one a drag. The console's other buttons stand in the bars beside the picture.
constexpr int TOUCH_DPAD = 4096 | 8192 | 16384 | 32768;  // up, right, down, left: one cross, where the finger is says which
struct TouchAction {
    const char* name;     // in config.ini: touch_l1 to touch_l4 and touch_r1 to touch_r4, the places from the top ("none": empty)
    int mask;             // the game's button; 0: fast forward, on and off
    const char* picture;
    ImagePtr image;
};
TouchAction g_touch_actions[] = {
    {"ff", 0, "", nullptr},          {"start", 2048, "options", nullptr}, {"select", 256, "share", nullptr},
    {"l", 4, "l1", nullptr},         {"r", 8, "r1", nullptr},             {"l2", 1, "l2", nullptr},
    {"r2", 2, "r2", nullptr},        {"triangle", 16, "triangle", nullptr}, {"square", 128, "square", nullptr},
    {"cancel", 64, "cross", nullptr}, {"confirm", 32, "circle", nullptr},
    {"dpad", TOUCH_DPAD, "dpad", nullptr},  // takes its place and the one below
};
ImagePtr g_dpad_lit[4];  // pressed up, right, down, left
constexpr int TOUCH_PLACES = 8;  // the left bar's four, then the right one's (SettingsActivity.java has the same defaults)
const char* const TOUCH_DEFAULTS[TOUCH_PLACES] = {"ff", "l", "dpad", "none", "triangle", "square", "confirm", "cancel"};
constexpr int TOUCH_GEAR = TOUCH_PLACES;  // under the left bar's four: opens the app's settings
ImagePtr g_gear;

// A cog on a dark disc, drawn here (4 x 4 samples a pixel).
ImagePtr gear_picture() {
    constexpr int N = 96, S = 4;
    auto img = std::make_shared<Image>();
    img->w = img->h = N;
    img->px.assign(size_t(N) * N * 4, 0);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) {
            int disc = 0, cog = 0;
            for (int k = 0; k < S * S; ++k) {
                const float dx = (float(x) + (float(k % S) + 0.5f) / S) / N * 2 - 1, dy = (float(y) + (float(k / S) + 0.5f) / S) / N * 2 - 1;
                const float d = std::hypot(dx, dy);
                disc += d < 0.98f;
                cog += d > 0.2f && d < (std::cos(8 * std::atan2(dy, dx)) > 0 ? 0.62f : 0.46f);
            }
            uint8_t* o = &img->px[(size_t(y) * N + size_t(x)) * 4];
            const int grey = disc ? 44 + 200 * cog / disc : 44;
            o[0] = o[1] = o[2] = uint8_t(grey);
            o[3] = uint8_t(128 * disc / (S * S));  // 128 is opaque in the engine's pictures
        }
    return img;
}

void open_app_settings() {
#ifdef __ANDROID__
    JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
    jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
    if (!env || !activity) return;
    jclass cls = env->GetObjectClass(activity);
    if (jmethodID open = env->GetMethodID(cls, "openSettings", "()V")) env->CallVoidMethod(activity, open);
    if (env->ExceptionCheck()) env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
#endif
}
std::atomic<bool> g_touch_ready{false};  // the pictures are loaded (by the machine's thread, once)

void load_touch_buttons() {
    for (TouchAction& a : g_touch_actions) a.image = a.mask ? g_skins.get("ps", a.picture) : g_skins.keycap(">>", "", false);
    const char* const lit[] = {"dpad_up", "dpad_right", "dpad_down", "dpad_left"};
    for (int i = 0; i < 4; ++i) g_dpad_lit[i] = g_skins.get("ps", lit[i]);
    g_gear = gear_picture();
    g_touch_ready = true;
}

class Touch {
public:
    static bool wanted() {
#ifdef __ANDROID__
        return true;
#else
        static const bool on = std::getenv("AMG_TOUCH") != nullptr;  // to try it with a touch screen on a computer
        return on;
#endif
    }
    void configure() {
        clear();
        for (int i = 0; i < TOUCH_PLACES; ++i) {
            const std::string key = std::string("touch_") + (i < 4 ? "l" : "r") + std::to_string(i % 4 + 1);
            std::string name = read_setting(key);
            if (name.empty()) name = TOUCH_DEFAULTS[i];
            places_[i] = nullptr;
            for (const TouchAction& a : g_touch_actions)
                if (name == a.name) places_[i] = &a;
        }
        for (int side = 0; side < TOUCH_PLACES; side += 4)  // the cross and the place it covers (SettingsActivity.java, layout)
            for (int row = 0; row < 4; ++row) {
                if (!is_dpad(side + row)) continue;
                const TouchAction* cross = places_[side + row];
                places_[side + row] = nullptr;
                row = std::min(row, 2);
                places_[side + row] = cross;
                places_[side + ++row] = nullptr;
            }
        const std::string size = read_setting("touch_size");
        scale_ = size == "small" ? 0.75f : size == "large" ? 1.3f : 1.0f;
        const int opacity = std::atoi(read_setting("touch_opacity").c_str());
        alpha_ = opacity >= 10 && opacity <= 100 ? float(opacity) / 100.0f : 0.45f;
        hidden_ = read_setting("touch_buttons") == "off";  // for who plays with a pad or a keyboard
        if (hidden_) reveal_gear();
    }
    void resize(int w, int h) {
        w_ = w;
        h_ = h;
    }
    void event(const SDL_TouchFingerEvent& e) {
        const float x = e.x * float(w_), y = e.y * float(h_);
        if (e.type == SDL_EVENT_FINGER_DOWN) down(e.fingerID, x, y);
        else if (e.type == SDL_EVENT_FINGER_MOTION) move(e.fingerID, x, y);
        else up(e.fingerID, e.type == SDL_EVENT_FINGER_CANCELED);
    }
    // A button of the game by touch or Android's Back. A quick press can begin and end between two frames of the game: it is
    // let go only once the machine has seen it.
    void press(int mask) {
        held |= mask;
        holds_.push_back({mask, latest_tick + 3, SDL_GetTicks() + 200, false});
    }
    void release(int mask) {
        for (Hold& h : holds_)
            if (h.mask == mask) h.over = true;
        update();
    }
    // Ends what has lasted long enough: the buttons let go, and the click of a tap.
    void update() {
        for (size_t i = 0; i < holds_.size();) {
            const Hold h = holds_[i];
            if (!h.over || (latest_tick < h.until && SDL_GetTicks() < h.limit)) {
                ++i;
                continue;
            }
            holds_.erase(holds_.begin() + std::ptrdiff_t(i));
            bool again = false;
            for (const Hold& other : holds_) again = again || other.mask == h.mask;
            if (!again) held &= ~h.mask;
        }
        if (tapping_ && (latest_tick >= tap_until_ || SDL_GetTicks() > tap_limit_)) {
            tapping_ = false;
            mouse_down = 0;
        }
    }
    void clear() {
        for (const Hold& h : holds_) held &= ~h.mask;
        holds_.clear();
        pressed_.clear();
        std::fill(std::begin(direction_), std::end(direction_), 0);
        main_ = 0;
        tapping_ = false;
        mouse_down = 0;
    }
    // With the buttons hidden, the gear has come or gone since the last picture.
    bool stale() const { return g_touch_ready && gear_drawn_ != gear_shown(); }
    void draw(GlRenderer& gpu) {
        if (!g_touch_ready) return;
        gear_drawn_ = gear_shown();
        if (gear_drawn_) {
            float cx, cy, size;
            place(TOUCH_GEAR, cx, cy, size);
            gpu.overlay(g_gear, cx, cy, size * 0.55f, size * 0.55f, alpha_, w_, h_);
        }
        if (hidden_) return;
        for (int i = 0; i < TOUCH_PLACES; ++i) {
            const TouchAction* a = places_[i];
            if (!a || !a->image) continue;
            float cx, cy, size;
            place(i, cx, cy, size);
            if (is_dpad(i)) {
                ImagePtr image = a->image;
                for (int k = 0; k < 4; ++k)
                    if (direction_[i] == 4096 << k && g_dpad_lit[k]) image = g_dpad_lit[k];
                gpu.overlay(image, cx, cy, size, size, is_pressed(i) ? 1.0f : alpha_, w_, h_);
                continue;
            }
            const bool lit = a->mask ? is_pressed(i) : turbo.load();
            const float k = size * 0.72f / float(std::max(a->image->w, a->image->h));
            gpu.overlay(a->image, cx, cy, float(a->image->w) * k, float(a->image->h) * k, lit ? 1.0f : alpha_, w_, h_);
        }
    }

private:
    enum Mode { Undecided, Drag, Wheel, Done };

    // Hidden buttons take the gear with them, but any touch brings it back for a moment: the settings stay within reach.
    bool gear_shown() const { return !hidden_ || SDL_GetTicks() < gear_until_; }
    void reveal_gear() { gear_until_ = SDL_GetTicks() + 3000; }
    void place(int i, float& cx, float& cy, float& size) const {
        const Viewport view = fitted_viewport(w_, h_);
        size = float(h_) / 5.5f * scale_;
        const float bar = std::max(float(view.x), size);  // without bars the buttons stand over the picture's edge
        const bool right = i >= 4 && i < TOUCH_PLACES;  // four places; the left has five, with the gear
        cx = right ? float(w_) - bar / 2 : bar / 2;
        cy = right ? float(h_) * (float(i - 4) + 0.5f) / 4.0f : float(h_) * (float(i == TOUCH_GEAR ? 4 : i) + 0.5f) / 5.0f;
        const float row = float(h_) / (right ? 4.0f : 5.0f);
        size = std::min(size, row);
        if (is_dpad(i)) {  // as wide as the bar lets it, in the middle of its two places
            size = std::min({float(h_) / 5.5f * scale_ * 1.5f, bar, row * 2});
            cy += row / 2;
        }
    }
    bool is_dpad(int i) const { return i < TOUCH_PLACES && places_[i] && places_[i]->mask == TOUCH_DPAD; }
    // The cross follows the finger, which may slide from one direction to another and out of the picture.
    void steer(int i, float x, float y) {
        float cx, cy, size;
        place(i, cx, cy, size);
        const float dx = x - cx, dy = y - cy;
        int now = direction_[i];
        if (std::max(std::abs(dx), std::abs(dy)) < size * 0.1f) now = 0;  // its centre
        else if (std::abs(dx) > std::abs(dy) * 1.2f) now = dx > 0 ? 8192 : 32768;
        else if (std::abs(dy) > std::abs(dx) * 1.2f || !now) now = dy > 0 ? 16384 : 4096;  // near a diagonal: as it was
        if (now == direction_[i]) return;
        if (direction_[i]) release(direction_[i]);
        direction_[i] = now;
        if (now) press(now);
        mouse_mode = false;
    }
    bool is_pressed(int i) const {
        for (const auto& [finger, button] : pressed_)
            if (button == i) return true;
        return false;
    }
    void down(SDL_FingerID id, float x, float y) {
        const bool gear = gear_shown();  // before this touch: one that only brings the gear back does not press it
        if (hidden_) reveal_gear();
        for (int i = 0; g_touch_ready && !hidden_ && i < TOUCH_PLACES; ++i) {
            if (!places_[i]) continue;
            float cx, cy, size;
            place(i, cx, cy, size);
            if (std::abs(x - cx) > size / 2 || std::abs(y - cy) > size / 2) continue;
            pressed_.emplace_back(id, i);
            if (is_dpad(i)) {
                steer(i, x, y);
            } else if (places_[i]->mask) {
                press(places_[i]->mask);
                mouse_mode = false;
            } else {
                turbo = !turbo;
            }
            return;
        }
        if (g_touch_ready && gear) {
            float cx, cy, size;
            place(TOUCH_GEAR, cx, cy, size);
            if (std::abs(x - cx) <= size / 2 && std::abs(y - cy) <= size / 2) {
                open_app_settings();
                return;
            }
        }
        if (main_) {  // a second finger: cancel, once
            if (mode_ == Undecided) mouse_right_click = true;
            if (mode_ == Drag) mouse_down = 0;
            mode_ = Done;
            return;
        }
        if (!contains(fitted_viewport(w_, h_), int(x), int(y))) return;
        main_ = id;
        mode_ = Undecided;
        x0_ = x;
        y0_ = y;
        mouse_x = int(x);
        mouse_y = int(y);
        mouse_cancelled = false;
        mouse_mode = true;
    }
    void move(SDL_FingerID id, float x, float y) {
        for (const auto& [finger, button] : pressed_)
            if (finger == id) {
                if (is_dpad(button)) steer(button, x, y);
                return;
            }
        if (id != main_ || !main_) return;
        if (mode_ == Undecided) {
            const float dx = std::abs(x - x0_), dy = std::abs(y - y0_);
            if (std::max(dx, dy) < float(h_) * 0.03f) return;
            mode_ = dy > dx ? Wheel : Drag;
            if (mode_ == Drag) {
                tapping_ = false;
                mouse_down = 1;
            }
        }
        if (mode_ == Drag) {
            mouse_x = int(x);
            mouse_y = int(y);
        } else if (mode_ == Wheel) {
            const float notch = float(h_) * 0.08f;
            while (y - y0_ >= notch) y0_ += notch, ++mouse_wheel;
            while (y0_ - y >= notch) y0_ -= notch, --mouse_wheel;
        }
    }
    void up(SDL_FingerID id, bool cancelled) {
        for (auto it = pressed_.begin(); it != pressed_.end(); ++it)
            if (it->first == id) {
                const int i = it->second;
                pressed_.erase(it);
                if (is_dpad(i)) {
                    if (is_pressed(i)) return;
                    if (direction_[i]) release(direction_[i]);
                    direction_[i] = 0;
                    return;
                }
                if (places_[i] && places_[i]->mask && !is_pressed(i)) release(places_[i]->mask);
                return;
            }
        if (id != main_ || !main_) return;
        main_ = 0;
        if (mode_ == Drag) {
            mouse_down = 0;
        } else if (mode_ == Undecided && !cancelled) {
            mouse_down = 1;
            tapping_ = true;
            tap_until_ = latest_tick + 3;
            tap_limit_ = SDL_GetTicks() + 200;
        }
    }

    struct Hold {
        int mask;
        long long until;  // the tick it lasts to at least, and the time it is not held beyond (a stopped machine)
        Uint64 limit;
        bool over;        // let go by the player
    };
    std::vector<Hold> holds_;
    const TouchAction* places_[TOUCH_PLACES] = {};
    int direction_[TOUCH_PLACES] = {};  // what each cross holds down, 0 for nothing
    float scale_ = 1.0f, alpha_ = 0.45f;
    bool hidden_ = false, gear_drawn_ = false;
    Uint64 gear_until_ = 0;
    int w_ = 1, h_ = 1;
    SDL_FingerID main_ = 0;
    Mode mode_ = Undecided;
    float x0_ = 0, y0_ = 0;
    bool tapping_ = false;
    long long tap_until_ = 0;
    Uint64 tap_limit_ = 0;
    std::vector<std::pair<SDL_FingerID, int>> pressed_;
};

ImagePtr pick_glyph(int slot, double centre_x) {
    using input::Family;
    const Family family = input::family();
    static const int BIT[] = {0, 64, 32, 16, 128, 0, 4, 8, 0};
    const int bit = slot == 8 ? (centre_x < 0 ? 256 : 2048) : BIT[slot];
    if (family == Family::Keyboard) {
        if (slot == 5) return g_skins.get("ps", "dpad_down");
        input::KeyLabel k = input::key_label(bit);
        return g_skins.keycap(k.text, k.symbol, slot == 6 || slot == 7);
    }
    std::string name = slot == 5 ? "dpad_down" : input::picture_of(bit, family);
    if (slot == 8 && family != Family::Xbox) name += "_small";
    if (name.empty()) return nullptr;
    return g_skins.get(family == Family::Xbox ? "xbox" : "ps", name);
}


// --- The debug overlay (F3) and the frame counter (the Frame counter row): text drawn as little squares in the scene's
// corner, from a 3x5 font, so it needs no texture and shows the same on every back end. Windows showed this in the title bar.
std::atomic<bool> g_debug_overlay{std::getenv("AMG_DEBUG_OVERLAY") != nullptr};  // F3, or on from the start
std::atomic<double> sim_fps{0.0}, sim_worst_ms{0.0};

const char* glyph(char c) {  // five rows of three, '1' lit
    static const struct { char c; const char* rows; } FONT[] = {
        {'0', "111101101101111"}, {'1', "010110010010111"}, {'2', "111001111100111"}, {'3', "111001111001111"},
        {'4', "101101111001001"}, {'5', "111100111001111"}, {'6', "111100111101111"}, {'7', "111001010010010"},
        {'8', "111101111101111"}, {'9', "111101111001111"}, {'A', "010101111101101"}, {'B', "110101110101110"},
        {'C', "011100100100011"}, {'D', "110101101101110"}, {'E', "111100110100111"}, {'F', "111100110100100"},
        {'G', "011100101101011"}, {'H', "101101111101101"}, {'I', "111010010010111"}, {'J', "001001001101010"},
        {'K', "101101110101101"}, {'L', "100100100100111"}, {'M', "101111111101101"}, {'N', "110101101101101"},
        {'O', "010101101101010"}, {'P', "110101110100100"}, {'Q', "010101101110011"}, {'R', "110101110101101"},
        {'S', "011100010001110"}, {'T', "111010010010010"}, {'U', "101101101101111"}, {'V', "101101101101010"},
        {'W', "101101111111101"}, {'X', "101101010101101"}, {'Y', "101101010010010"}, {'Z', "111001010100111"},
        {'.', "000000000000010"}, {':', "000010000010000"}, {'-', "000000111000000"}, {'/', "001001010100100"},
        {'%', "101001010100101"}, {'x', "000101010101000"}};
    for (const auto& g : FONT)
        if (g.c == c) return g.rows;
    return nullptr;
}

void append_text(Scene& scene, double x, double y, const std::string& text) {
    const double pixel = 3.0;
    auto square = [&](double px, double py, double alpha) {
        DrawItem d;
        d.layer = 1000;
        d.order = INT64_MAX;
        d.rect[2] = d.rect[3] = pixel;
        d.centre[0] = px + pixel / 2;
        d.centre[1] = py + pixel / 2;
        d.alpha = alpha;
        d.light[0] = d.light[1] = d.light[2] = alpha > 0.9 ? 1.0 : 0.0;
        d.ui = true;
        scene.items.push_back(d);
    };
    for (char ch : text) {
        const char c = ch >= 'a' && ch <= 'z' && ch != 'x' ? char(ch - 32) : ch;
        if (const char* rows = glyph(c))
            for (int i = 0; i < 15; ++i)
                if (rows[i] == '1') {
                    square(x + (i % 3) * pixel + 1, y + (i / 3) * pixel + 1, 0.55);  // a shadow, so it reads on white
                    square(x + (i % 3) * pixel, y + (i / 3) * pixel, 1.0);
                }
        x += 4 * pixel;
    }
}

void append_overlay(Scene& scene, double shown_fps, int render_w, int render_h) {
    const double x = -SCREEN_W / 2.0 + 14.0, y = -SCREEN_H / 2.0 + 12.0, line = 21.0;
    char buf[96];
    if (!g_debug_overlay) {
        std::snprintf(buf, sizeof buf, "%.0f FPS", shown_fps);
        append_text(scene, x, y, buf);
        return;
    }
    std::vector<std::string> lines;
    std::snprintf(buf, sizeof buf, "GAME %.1f FPS  SHOWN %.1f FPS", sim_fps.load(), shown_fps);
    lines.push_back(buf);
    std::snprintf(buf, sizeof buf, "WORST FRAME %.1f MS", sim_worst_ms.load());
    lines.push_back(buf);
    std::snprintf(buf, sizeof buf, "TICK %lld  ITEMS %zu", latest_tick.load(), scene.items.size());
    lines.push_back(buf);
    std::snprintf(buf, sizeof buf, "RENDER %dx%d  WINDOW %dx%d", render_w, render_h, g_client_w.load(), g_client_h.load());
    lines.push_back(buf);
    lines.push_back("INPUT " + input::describe());
    for (size_t i = 0; i < lines.size(); ++i) append_text(scene, x, y + double(i) * line, lines[i]);
}

void tell(const std::string& text) { SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Amagami", text.c_str(), nullptr); }

// crash.txt in the program's data folder (else the temporary one): the version, what happened, where the scripts were and the
// last lines they printed. Returns its path, "" if it could not be written (win_main.cpp's save_report, without Win32).
std::string save_report(const std::string& headline) {
    std::string folder = paths::config_file();
    folder = folder.empty() ? std::string(".") : std::filesystem::u8path(folder).parent_path().u8string();
    std::error_code ec;
    for (const std::string& dir : {folder, std::filesystem::temp_directory_path(ec).u8string()}) {
        if (dir.empty()) continue;
        std::filesystem::create_directories(std::filesystem::u8path(dir), ec);
        const std::string path = (std::filesystem::u8path(dir) / "crash.txt").u8string();
        std::ofstream f(std::filesystem::u8path(path));
        if (!f) continue;
        f << "open-amagami (" << (sizeof(void*) == 8 ? "64-bit" : "32-bit") << ")\n" << headline << "\n";
        if (VM* vm = g_vm.load()) {
            f << "script tick " << vm->tick << "\n";
            for (size_t i = vm->out.size() > 30 ? vm->out.size() - 30 : 0; i < vm->out.size(); ++i) f << "out: " << vm->out[i] << "\n";
        }
        f << "Please send this file with a description of what you were doing: https://github.com/hokagocafe/open-amagami/issues\n";
        return path;
    }
    return "";
}

void report(const std::string& message, const std::string& headline) {
    const std::string path = save_report(headline);
    tell(message + "\n\n" + (path.empty() ? ui::tr("A report could not be saved: the program's data folder cannot be written.")
                                           : ui::fmt("A report of what happened was saved in:\n{0}", {path})));
}

std::atomic<bool> g_reporting{false};
extern "C" void on_fatal_signal(int sig) {
    if (g_reporting.exchange(true)) std::_Exit(3);
    report(ui::tr("The program stopped unexpectedly."), "The program crashed, signal " + std::to_string(sig));
    std::_Exit(3);
}

// --- The machine's thread (win_main.cpp's machine_thread, without the window's own business) -----
void machine_thread(std::string root) {
#ifdef _WIN32
    opt_out_of_throttling(false);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
#endif
    try {
        using clock = std::chrono::steady_clock;
        const auto splash_start = clock::now();
        ImagePtr splash;
        if (!std::getenv("AMG_NO_SPLASH") && read_setting("splash") != "off")
            splash = load_picture(beside_program("AMG_SPLASH", {"/art/splash.png", "/../../port/art/splash.png"}, false));
        auto show_splash = [&](double alpha) {
            auto scene = std::make_shared<Scene>();
            DrawItem item;
            item.image = splash;
            item.rect[2] = splash->w;
            item.rect[3] = splash->h;
            item.alpha = alpha;
            scene->items.push_back(item);
            publish(std::move(scene));
        };
        if (splash) show_splash(1.0);
        VM::script_dir = beside_program(nullptr, {"/script", "/../../port/script"}, true);
        VM vm(root);
        g_vm = &vm;
        struct Forget {
            ~Forget() { g_vm = nullptr; }
        } forget;
        vm.save_dir = g_save_dir;
        vm.max_steps = INT64_MAX;
        vm.profile_prims = std::getenv("AMG_PROFILE_PRIMS") != nullptr;
        if (vm.profile_prims) std::freopen("build/slowprim.log", "w", stderr);  // tools/tour.py reads it
        install_graphics(vm);
        if (g_skins.load(beside_program("AMG_SKINS", {"/skins", "/../../port/skins"}, true)) > 0) vm.graphics->glyph_picker = pick_glyph;
        if (Touch::wanted()) load_touch_buttons();
        if (!std::getenv("AMG_NO_WARM")) vm.graphics->warm({"bg/139_11", "bg/139_20", "bg/130_10"});
        AudioEngine audio(root);
        audio.set_async_tracks(true);
        audio.warm_voices();
        install_audio(vm, &audio);
        const bool silent = std::getenv("AMG_NO_AUDIO") != nullptr;
        auto sound_frame = [&]() {
            int16_t frame[size_t(AUDIO_RATE / 60) * 2];
            if (g_borrowed > 0 && queued_sound() >= g_target) {
                --g_borrowed;
                return;
            }
            audio.render(frame, size_t(AUDIO_RATE / 60));
            if (silent) return;
            queue_sound(frame, size_t(AUDIO_RATE / 60) * 2);
            for (int extra = 0; extra < 4 && queued_sound() < g_target; ++extra) {
                audio.render(frame, size_t(AUDIO_RATE / 60));
                queue_sound(frame, size_t(AUDIO_RATE / 60) * 2);
            }
        };
        if (!silent) {
            vm.on_busy = [&audio](VM&) {
                int16_t frame[size_t(AUDIO_RATE / 60) * 2];
                if (g_hidden || queued_sound() >= CUSHION_MAX) return;
                audio.render(frame, size_t(AUDIO_RATE / 60));
                queue_sound(frame, size_t(AUDIO_RATE / 60) * 2);
                ++g_borrowed;
            };
            vm.graphics->mouth_level = [&audio](int speaker) { return audio.mouth_level(speaker); };
            vm.graphics->lip_step = [&audio] { audio.lip_step(); };
        }
        {
            input::Settings in = input_settings_from([](const char* key) {
                const std::string k = key;
                return setting_or_env(k == "confirm" ? "AMG_CONFIRM" : k == "fallback" ? "AMG_FALLBACK" : "AMG_GLYPHS", key);
            });
            const char* fake = std::getenv("AMG_FAKE_PAD");
            input::init(in, fake ? fake : "");
        }
        {  // the text window (docs/technical/text-window.md): when the launcher turned it on
            textwin::Hooks hooks;
            hooks.read_setting = [](const std::string& key) { return read_setting(key); };
            hooks.write_setting = [](const std::string& key, const std::string& value) { write_setting(key, value); };
            hooks.last_voice = [&audio]() {
                const AudioEngine::VoiceStart s = audio.last_voice();
                return textwin::VoiceRef{s.serial, s.device, s.number, s.volume};
            };
            // On the second channel, as the game's own backlog does (play2): the mouths do not move and the line on the
            // first channel, if any, goes on.
            hooks.replay_voice = [&audio](const textwin::VoiceRef& v) {
                audio.voice_stop_all(1);
                audio.voice_play(v.device, 1, v.number, v.volume);
            };
            if (textwin::wanted(hooks)) textwin::start(hooks);
        }
        MenuPointer pointer;
        MouseMenus menus;
        std::shared_ptr<const Scene> last_scene;
        bool mouse_was_down = false;
        vm.on_rumble = [](double strength, bool on) {
            if (on) input::rumble(strength, 250);
        };
        vm.live_buttons = [] { return held.load() | pad_held.load() | menu_held.load() | scripted_buttons(); };
        if (const char* e = std::getenv("AMG_PRESSES")) {
            std::string all = e;
            for (size_t from = 0; from < all.size();) {
                size_t semi = all.find(';', from);
                if (semi == std::string::npos) semi = all.size();
                long long tick = 0, frames = 3;
                int mask = 0;
                if (std::sscanf(all.substr(from, semi - from).c_str(), "%lld:%i:%lld", &tick, &mask, &frames) >= 2)
                    script_presses.emplace_back(tick, tick + frames - 1, mask);
                from = semi + 1;
            }
        }
        vm.graphics->smooth = true;
        vm.on_shot = [](VM& v, const std::string& file) { v.graphics->save_png(file); };

        auto next = clock::now();
        const auto period = std::chrono::microseconds(16667);
        const int HIDDEN_TICKS = 31;  // the first frames run unseen behind the splash (win_main.cpp)
        bool splash_over = !splash;
        g_hidden = !splash_over;
        auto wait_splash = [&]() {
            const double hold = 4.0, fade = 0.5;
            double skipped_at = -1.0;
            for (;;) {
                const double t = std::chrono::duration<double>(clock::now() - splash_start).count();
                std::array<int, 4> axes{};
                const bool pressed = (held.load() | input::poll_pads(axes) | menu_held.load()) != 0 || mouse_down.load() != 0;
                if (skipped_at < 0 && t > 0.8 && pressed) skipped_at = t;
                const double end = skipped_at >= 0 ? std::min(hold, skipped_at + 0.3) : hold;
                if (quit || t >= end) break;
                show_splash(std::min(1.0, (end - t) / (skipped_at >= 0 ? 0.3 : fade)));
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
        };
        static const bool profiling = std::getenv("AMG_PROFILE") != nullptr;
        std::vector<std::array<float, 3>> profile;  // AMG_PROFILE: interval, frame, instructions (build/profile.csv)
        int64_t last_steps = 0;
        auto profile_prev = clock::now();
        bool waited = false;  // the splash or F8 held this frame on purpose: its interval is not a slow frame
        vm.on_tick = [&](VM& v) {
            auto seg0 = clock::now();
            if (g_paused || g_background) {
                while ((g_paused || g_background) && !quit) std::this_thread::sleep_for(std::chrono::milliseconds(16));
                next = clock::now();
                waited = true;
            }
            if (quit) {
                v.max_steps = 0;
                return;
            }
            if (!splash_over) {
                if (v.tick < HIDDEN_TICKS) {
                    v.graphics->step(1.0);
                    int16_t frame[size_t(AUDIO_RATE / 60) * 2];
                    audio.render(frame, size_t(AUDIO_RATE / 60));
                    return;
                }
                wait_splash();
                splash_over = true;
                g_hidden = false;
                next = clock::now();
                waited = true;
                seg0 = next;
            }
            v.graphics->step(1.0);
            const auto seg1 = clock::now();
            sound_frame();
            const auto seg2 = clock::now();
            if (shot_request.exchange(false)) {
                v.graphics->save_png("build/shot.png");
                if (std::FILE* f = std::fopen("build/shot.png.txt", "w")) {
                    const std::string d = v.graphics->describe();
                    std::fwrite(d.data(), 1, d.size(), f);
                    std::fclose(f);
                }
            }
            const auto seg3 = clock::now();
            pad_held = input::poll_pads(pad_axes);
            const auto seg4 = clock::now();
            {  // the mouse as the touch screen and the menus' pointer (win_main.cpp)
                const Viewport view = fitted_viewport(g_client_w.load(), g_client_h.load());
                static int last_others = 0;
                const int others = held.load() | pad_held.load();
                if (others & ~last_others) {
                    menus.yield();
                    mouse_mode = false;
                    if (pad_held.load() & ~last_others) hide_cursor_request = true;
                }
                last_others = others;
                if (mouse_cancelled.exchange(false) || view.width <= 0 || view.height <= 0) {
                    v.touch.cancel();
                    menus.yield();
                    v.graphics->hide_uid = 0;
                    v.graphics->hide_image = nullptr;
                    menu_held = 0;
                    mouse_was_down = false;
                } else {
                    const double fx = (mouse_x - view.x) / double(view.width), fy = (mouse_y - view.y) / double(view.height);
                    const double mxu = (fx - 0.5) * (SCREEN_W / VIEW_UNIT), myu = (fy - 0.5) * (SCREEN_H / VIEW_UNIT);
                    Scene seen;
                    if (last_scene) seen = Graphics::pointer_scene(*last_scene);
                    const double tu = seen.ui_u > 0 ? seen.ui_u : 1.0;
                    v.touch.update(mouse_down.load() != 0, seen.ui_ax + (mxu - seen.ui_ax) / tu, seen.ui_ay + (myu - seen.ui_ay) / tu, v.tick);
                    const bool down = mouse_down.load() != 0, click = down && !mouse_was_down;
                    mouse_was_down = down;
                    const bool inside = contains(view, mouse_x, mouse_y);
                    if (last_scene) {
                        MenuPictures pics;
                        pics.cursor = v.graphics->ui_image(20, 0);
                        if (pics.cursor && cursor_art::set_source(pics.cursor->w, pics.cursor->h, pics.cursor->px.data())) cursor_art_new = true;
                        pics.back = v.graphics->ui_image(62, 2);
                        const bool right = mouse_right_click.exchange(false) && inside;
                        const int wheel = mouse_wheel.exchange(0);
                        int native_mask = 0;
                        if (menus.update(v, seen, mxu, myu, inside, down, click && inside, right, wheel, native_mask)) {
                            menu_held = native_mask;
                            menu_on_screen = true;
                            v.graphics->hide_uid = mouse_mode.load() ? menus.arrow_uid : 0;
                            v.graphics->mark = mouse_mode.load() ? menus.mark : Graphics::SelectionMark();
                            v.graphics->hide_image = mouse_mode.load() ? pics.cursor : nullptr;
                        } else {
                            v.graphics->hide_uid = 0;
                            v.graphics->hide_image = nullptr;
                            menu_held = pointer.update(seen, pics, mxu, myu, inside, down, click && inside, right, wheel);
                            menu_on_screen = false;
                        }
                    }
                }
            }
            for (int k = 0; k < 4; ++k) v.analog[k] = pad_axes[size_t(k)];
            {  // AMG_INPUT_LOG: one line per change of the buttons, for replaying a session with --press (record_session)
                static const bool input_log = std::getenv("AMG_INPUT_LOG") != nullptr;
                static int last_mask = 0;
                const int mask = held.load() | pad_held.load();
                if (input_log && mask != last_mask) {
                    std::fprintf(stderr, "input %lld %d\n", (long long)v.tick, mask);
                    std::fflush(stderr);
                }
                last_mask = mask;
            }
            std::shared_ptr<const Scene> scene = v.graphics->scene();
            last_scene = scene;
            textwin::feed(*scene, v.tick);
            publish(std::move(scene));
            latest_tick = v.tick;
            if (profiling) {  // as win_main.cpp did: SLOWFRAME, HOTFRAME and build/profile.csv
                const auto t = clock::now();
                auto ms = [](clock::time_point x, clock::time_point y) { return std::chrono::duration<double, std::milli>(y - x).count(); };
                const double interval_ms = ms(profile_prev, t);
                profile_prev = t;
                const bool held_on_purpose = std::exchange(waited, false);
                if (interval_ms > 30 && !held_on_purpose)  // where a long frame went (the rest of it ran in the scripts)
                    std::fprintf(stderr, "SLOWFRAME %lld %.1f ms: step %.1f sound %.1f pads %.1f total-in-tick %.1f\n", (long long)v.tick,
                                 interval_ms, ms(seg0, seg1), ms(seg1, seg2), ms(seg3, seg4), ms(seg0, t));
                if (v.profile_prims) {  // HOTFRAME: where a frame of many instructions went (the counts restart every frame)
                    const bool hot = v.steps - last_steps > 100000;
                    std::vector<std::pair<uint64_t, std::string>> rows;
                    for (auto& [cname, cls] : v.classes)
                        for (auto* table : {&cls->imethods, &cls->cmethods})
                            for (auto& [key, callable] : *table)
                                if (Method* m = callable.method.get(); m && m->cls == cls.get() && m->executed) {
                                    if (hot) rows.push_back({m->executed, cname + (table == &cls->cmethods ? "." : "#") + m->name});
                                    m->executed = 0;
                                }
                    std::sort(rows.rbegin(), rows.rend());
                    for (size_t i = 0; i < rows.size() && i < 6; ++i)
                        std::fprintf(stderr, "HOTFRAME %lld %llu %s\n", (long long)v.tick, (unsigned long long)rows[i].first, rows[i].second.c_str());
                }
                profile.push_back({float(interval_ms), float(v.tick), float(v.steps - last_steps)});
                last_steps = v.steps;
                if (profile.size() % 600 == 0) {
                    if (std::FILE* f = std::fopen("build/profile.csv", "w")) {
                        for (auto& q : profile) std::fprintf(f, "%d,%.2f,0,0,0,%d\n", int(q[1]), q[0], int(q[2]));
                        std::fclose(f);
                    }
                }
            }
            {  // the game's rate and its worst interval, for the overlay
                static auto rate_start = clock::now(), prev = clock::now();
                static int frames = 0;
                static double worst = 0.0;
                const auto t = clock::now();
                worst = std::max(worst, std::chrono::duration<double, std::milli>(t - prev).count());
                prev = t;
                if (++frames == 60) {
                    sim_fps = 60.0 / std::chrono::duration<double>(t - rate_start).count();
                    sim_worst_ms = worst;
                    rate_start = t;
                    frames = 0;
                    worst = 0.0;
                }
            }
            if (turbo && g_ff_speed <= 0) {
                next = clock::now();
                return;
            }
            next += turbo ? period / g_ff_speed.load() : period;
            const auto now = clock::now();
#ifdef __ANDROID__
            if (now < next) std::this_thread::sleep_until(next);  // no busy wait: it would cost battery
#else
            if (next - now > std::chrono::milliseconds(2)) std::this_thread::sleep_until(next - std::chrono::milliseconds(2));
            while (clock::now() < next) {
            }
#endif
            if (now - next > period * 5) next = clock::now();
        };
        const std::string error = vm.run();
        if (!error.empty())
            report(ui::fmt("The game stopped because of an error in its scripts:\n{0}", {error.substr(0, 500)}), "A script stopped the game: " + error.substr(0, 1500));
    } catch (std::exception& e) {
        report(ui::fmt("The game could not start:\n{0}", {std::string(e.what()).substr(0, 400)}), std::string("The game could not start: ") + e.what());
    }
    quit = true;
    scene_ready.notify_all();
    SDL_Event ev{};
    ev.type = SDL_EVENT_QUIT;
    SDL_PushEvent(&ev);
}

bool confirm_quit(SDL_Window* w) {
    if (quit) return true;
    held = 0;
    mouse_down = 0;
    const SDL_MessageBoxButtonData buttons[] = {{SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "No"}, {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, "Yes"}};
    const std::string text = ui::tr("Quit the game?\nProgress that has not been saved is lost.");
    const SDL_MessageBoxData box{SDL_MESSAGEBOX_INFORMATION, w, "Amagami", text.c_str(), 2, buttons, nullptr};
    int pressed = 0;
    return SDL_ShowMessageBox(&box, &pressed) && pressed == 1;
}

// The player's picture settings, applied on the GL thread (the settings rows save from the machine's thread).
void apply_settings(GlRenderer& gpu, SDL_Window* w) {
    const char* e = std::getenv("AMG_UI_SCALE");
    const int percent = std::atoi((e ? std::string(e) : read_setting("uiscale")).c_str());
    UI_SCALE = percent >= 40 && percent <= 100 ? percent / 100.0 : 1.0;
    const std::string f = setting_or_env("AMG_FILTER", "filter");
    gpu.set_filter(f == "sharp" ? 1 : f == "pixels" ? 2 : f == "bicubic" ? 3 : f == "lanczos" ? 4 : f == "sharpen" ? 5 : 0);
    SDL_GL_SetSwapInterval(read_setting("vsync") != "off" ? 1 : 0);
    g_show_fps = read_setting("fps") == "on";
    g_ff_speed = std::atoi(read_setting("ffspeed").c_str());  // "max" or empty: 0
    g_ff_toggle = read_setting("ffmode") == "toggle";
    const std::string idle = read_setting("cursorhide");
    g_cursor_idle_ms = idle == "off" ? 0 : idle == "10" ? 10000 : 3000;
    const double b = std::atof(read_setting("brightness").c_str()), g = std::atof(read_setting("gamma").c_str());
    gpu.set_tone(b >= 50 && b <= 200 ? float(b / 100.0) : 1.0f, g >= 0.5 && g <= 2.0 ? float(g) : 1.0f);
    const std::string a = setting_or_env("AMG_ASPECT", "aspect"), r = setting_or_env("AMG_RENDER", "render");
    g_aspect = a == "fill" ? 1 : a == "stretch" ? 2 : a == "whole" ? 3 : a == "blur" ? 4 : 0;
    gpu.set_aspect(g_aspect);
    gpu.set_render_scale(r.size() == 1 && r[0] >= '1' && r[0] <= '4' ? r[0] - '0' : 0);
#ifdef __ANDROID__
    const bool full = true;
#else
    const bool full = read_setting("window") == "fullscreen";
#endif
    if (full != ((SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN) != 0)) SDL_SetWindowFullscreen(w, full);
}

#ifdef __ANDROID__
// The app's folders (AmagamiActivity unpacked the program's files), its log and, for development, `env.txt` in the data
// folder: one AMG_NAME=VALUE a line.
void android_start() {
    const char* inside = SDL_GetAndroidInternalStoragePath();
    const char* outside = SDL_GetAndroidExternalStoragePath();
    const std::string data = outside ? outside : inside ? inside : "";
    paths::set_folders(std::string(inside ? inside : "") + "/program", data);
    std::freopen((data + "/log.txt").c_str(), "w", stderr);
    std::setvbuf(stderr, nullptr, _IOLBF, 4096);
    std::ifstream env(data + "/env.txt");
    for (std::string line; std::getline(env, line);) {
        if (!line.empty() && line.back() == 13) line.pop_back();
        const size_t eq = line.find('=');
        if (line.rfind("AMG_", 0) == 0 && eq != std::string::npos) set_env(line.substr(0, eq).c_str(), line.substr(eq + 1).c_str());
    }
}

// Called at once, on the thread the event comes from: afterwards SDL may stop the event loop until the app is back.
bool SDLCALL on_life_cycle(void*, SDL_Event* e) {
    if (e->type == SDL_EVENT_WILL_ENTER_BACKGROUND) g_background = true;
    if (e->type == SDL_EVENT_DID_ENTER_FOREGROUND) {
        settings_changed = true;  // the launcher's settings screen may have been used meanwhile
        g_background = false;
    }
    return true;
}
#endif

}  // namespace

int main(int argc, char** argv) {
#ifdef __ANDROID__
    android_start();
#endif
    paths::use_user_folder();
#ifndef __ANDROID__  // the system writes its own crash report there, and a message box from a signal would hang
    for (int sig : {SIGSEGV, SIGILL, SIGFPE, SIGABRT}) std::signal(sig, on_fatal_signal);
    std::set_terminate([] { on_fatal_signal(0); });
#endif
    if (std::getenv("AMG_TEST_CRASH"))  // for testing the report: stops the program on purpose after three seconds
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::seconds(3));
            std::raise(SIGSEGV);
        }).detach();
    static std::unique_ptr<dialog::Service> sdl_dialogs = dialog::make_sdl(), other_dialogs;
    if (const char* mode = std::getenv("AMG_LAUNCHER_UI"); mode && std::string(mode) == "scripted") {
        const char* answers = std::getenv("AMG_LAUNCHER_ANSWERS");
        const char* log = std::getenv("AMG_LAUNCHER_UI_LOG");
        other_dialogs = dialog::make_scripted(answers ? answers : "", log ? log : "");
        dialog::set(other_dialogs.get());
    } else {
        dialog::set(sdl_dialogs.get());
    }
#ifndef __ANDROID__
    updater::cleanup();
#endif
    std::vector<std::string> args(argv + 1, argv + argc);
    auto value_after = [&](const std::string& flag) {
        for (size_t i = 0; i + 1 < args.size(); ++i)
            if (args[i] == flag) return args[i + 1];
        return std::string();
    };
    auto has = [&](const std::string& flag) { return std::find(args.begin(), args.end(), flag) != args.end(); };
    amg::port_settings::load = [](const std::string& key) { return read_setting(key); };
    amg::port_settings::save = [](const std::string& key, const std::string& value) {
        write_setting(key, value);
        input::set_settings(input_settings_from([](const char* k) { return read_setting(k); }));
        input::load_keys([](const std::string& k) { return read_setting(k); });
        input::load_pad_buttons([](const std::string& k) { return read_setting(k); });
        settings_changed = true;
    };
    input::load_keys([](const std::string& k) { return read_setting(k); });
    input::load_pad_buttons([](const std::string& k) { return read_setting(k); });
    ui::init(read_setting("ui_lang"));
    const bool by_command = !args.empty() && (launcher::is_cli_command(args[0]) || launcher::looks_like_command(args[0]));
    static std::unique_ptr<dialog::Service> console;
    if (by_command) {
        console = dialog::make_console(launcher::cli_forced_answer(args));
        if (!std::getenv("AMG_LAUNCHER_UI")) dialog::set(console.get());
    }
    std::string root;
#ifdef __ANDROID__
    // The setup screen (SetupActivity.java) is the launcher: it has imported the game before this runs.
    root = paths::game_dir();
    if (const std::string problem = folder_problem(root); !problem.empty()) {
        SDL_Init(SDL_INIT_VIDEO);
        tell(problem);
        return 1;
    }
#else
    if (value_after("--root").empty() && value_after("--save-dir").empty()) {
        const std::string blocked = launcher::unwritable_data_folder();
        if (!blocked.empty()) {
            // Everything is beside the program on every system (D-048), so the cure is to move the program's folder.
            dialog::show(ui::fmt("The program cannot write in its own folder:\n{0}\n\nYour settings and saves would be lost. Move the program folder somewhere you can write to (for example Documents or the Desktop) and start it again.", {blocked}),
                         Buttons::Ok, Icon::Warning);
            return by_command ? 1 : 0;
        }
    }
    const bool only_help = by_command && (args[0] == "help" || args[0] == "--help" || args[0] == "-h");
    if (!only_help) launcher::offer_legacy_migration([](const std::string& key, const std::string& value) { write_setting(key, value); });
    if (by_command) {  // D-051: the command line is the first front end
        const launcher::ProjectSpec cli_spec = make_spec();
        const launcher::CliResult result = launcher::run_cli(cli_spec, args);
        if (!result.start_game) return result.exit_code;
        root = result.root;
    } else {
        const bool developer = !value_after("--root").empty() || !value_after("--import").empty() || has("--reimport") || has("--start");
        std::string remembered = read_setting("root");
        if (remembered.empty() && check_game_folder(".").empty()) remembered = ".";
        SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
        SDL_Init(0);
        const bool shift = (SDL_GetModState() & SDL_KMOD_SHIFT) != 0;
        const bool skip = developer || (read_setting("launcher") == "skip" && !shift && !remembered.empty() && folder_problem(remembered).empty());
        if (skip) {
            std::string wanted = value_after("--root");
            {  // the game's folder holds extracted/; a path to extracted/ itself is taken as its parent
                std::filesystem::path p = std::filesystem::u8path(wanted);
                if (p.filename().empty()) p = p.parent_path();
                if (p.filename() == "extracted") wanted = p.parent_path().u8string();
            }
            root = choose_root(wanted, value_after("--import"), has("--reimport"));
        } else {
            const launcher::ProjectSpec services = make_spec();
            root = launcher::run_sdl(services, remembered);
        }
    }
#endif
    if (root.empty()) return 0;
    g_save_dir = value_after("--save-dir");
    std::string lang = !value_after("--lang").empty() ? value_after("--lang") : read_setting("lang");
    if (!lang.empty()) set_env("AMG_LANG", lang.c_str());
    if (has("--skip-prologue")) set_env("AMG_SKIP_PROLOGUE", "1");
#ifdef __ANDROID__
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    SDL_AddEventWatch(on_life_cycle, nullptr);
#else
    if (value_after("--root").empty()) shortcut::refresh_next_to_program("Amagami", root);
#endif
    if (Touch::wanted()) SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");  // class Touch reads the fingers itself

    GlRenderer::before_context();
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");  // the launcher's window closing is not the end
    SDL_FlushEvent(SDL_EVENT_QUIT);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "SDL: %s\n", SDL_GetError());
        return 1;
    }
    read_screen_settings();
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
#ifdef __ANDROID__
    const bool gles = true;
#else
    const bool gles = std::getenv("AMG_GL_ES") != nullptr;
#endif
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, gles ? 0 : 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, gles ? SDL_GL_CONTEXT_PROFILE_ES : SDL_GL_CONTEXT_PROFILE_CORE);
    int ww = std::atoi(read_setting("ww").c_str()), wh = std::atoi(read_setting("wh").c_str());
    if (ww < 320 || wh < 180) {
        ww = SCREEN_W * 2;
        wh = SCREEN_H * 2;
        if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay())) {
            const double k = std::max(0.5, std::min(mode->w * 0.8 / SCREEN_W, mode->h * 0.8 / SCREEN_H));
            ww = int(SCREEN_W * k + 0.5);
            wh = int(SCREEN_H * k + 0.5);
        }
    }
    SDL_Window* window = SDL_CreateWindow("Amagami", ww, wh, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
#if !defined(_WIN32) && !defined(__ANDROID__)
    // The X server went away (the session ended): Xlib's default calls exit(), whose static destructors then run under
    // the game's thread (a double free, and a crash report for nothing). Leave at once instead. libX11 is SDL's, loaded
    // already when the video driver is X11; under Wayland it is not there and nothing is done.
    if (void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD)) {
        using IoHandler = int (*)(void*);
        if (auto set = reinterpret_cast<IoHandler (*)(IoHandler)>(dlsym(x11, "XSetIOErrorHandler")))
            set([](void*) -> int { _Exit(0); });
    }
#endif
    if (window) {
        const std::string sx = read_setting("wx"), sy = read_setting("wy");
        if (!sx.empty() && !sy.empty()) {  // where the player left it, while that is still on a screen
            const SDL_Point at{std::atoi(sx.c_str()), std::atoi(sy.c_str())};
            if (SDL_GetDisplayForPoint(&at)) SDL_SetWindowPosition(window, at.x, at.y);
        }
        set_game_icon(window, root);
        if (read_setting("window") == "fullscreen") SDL_SetWindowFullscreen(window, true);
    }
    SDL_GLContext gl = window ? SDL_GL_CreateContext(window) : nullptr;
    std::unique_ptr<GlRenderer> gpu = gl ? GlRenderer::create(reinterpret_cast<GlRenderer::GetProc>(SDL_GL_GetProcAddress), SCREEN_W, SCREEN_H) : nullptr;
    if (!gpu) {
        // Since v0.4 the picture is drawn with OpenGL only (D-059): say what to try and where to go back (R1-4).
        tell(ui::fmt("This computer's graphics driver does not offer OpenGL 3.3, which this version needs to draw the game.\n\nUpdate the graphics driver and start the program again. Version 0.3 of the program still works without it, from the releases page. Please report the problem there, with the line below.\n\n{0}",
                     {std::string(SDL_GetError())}));
        return 1;
    }
#ifdef _WIN32
    opt_out_of_throttling(true);
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    timeBeginPeriod(1);  // 1 ms timer resolution for the frame pacing
#endif
    open_sound_device();
    std::thread(machine_thread, root).detach();

    SDL_Cursor* cursor = nullptr;
    int cursor_size = 0;
    Uint64 cursor_moved = SDL_GetTicks();
    SDL_HideCursor();  // none until the game's arrow is read
    bool cursor_shown = false;
    auto show_cursor = [&](bool on) {
        if (on) cursor_moved = SDL_GetTicks();
        if (on == cursor_shown) return;
        cursor_shown = on;
        on && cursor ? SDL_ShowCursor() : SDL_HideCursor();
    };
    std::shared_ptr<const Scene> shown;
    bool redraw = true;
    double shown_fps = 0.0;
    Touch touch;
    while (!quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (textwin::event(ev)) continue;  // the text window's own
            const float density = SDL_GetWindowPixelDensity(window);
            switch (ev.type) {
                case SDL_EVENT_QUIT:  // the system asks (SIGTERM, logging out) or the machine ended: no question
                    quit = true;
                    break;
                case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                    if (confirm_quit(window)) quit = true;
                    break;
                case SDL_EVENT_FINGER_DOWN:
                case SDL_EVENT_FINGER_MOTION:
                case SDL_EVENT_FINGER_UP:
                case SDL_EVENT_FINGER_CANCELED:
                    if (Touch::wanted()) {
                        touch.event(ev.tfinger);
                        redraw = true;
                    }
                    break;
                case SDL_EVENT_KEY_DOWN: {
                    if (ev.key.key == SDLK_AC_BACK) {  // Android's Back: the game's cancel
                        if (!ev.key.repeat) touch.press(64);
                        break;
                    }
                    const int vk = virtual_key(ev.key.key);
                    if (vk == 0x1B) {
                        if (!ev.key.repeat && confirm_quit(window)) quit = true;
                    } else if (vk == 0x77) {  // F8: the launcher's window as the options, the game paused meanwhile
                        if (!ev.key.repeat) {
                            held = 0;
                            mouse_down = 0;
                            g_paused = true;
                            launcher::ProjectSpec services = make_spec();
                            services.in_game = true;  // launcher-only rows (the text window) are left out
#ifdef _WIN32
                            _putenv_s("AMG_LAUNCHER_AUTOSTART", "");
#else
                            unsetenv("AMG_LAUNCHER_AUTOSTART");
#endif
                            launcher::run_sdl(services, read_setting("root"));
                            SDL_GL_MakeCurrent(window, gl);  // the launcher's renderer may have made its own context current
                            input::load_keys([](const std::string& k) { return read_setting(k); });
                            input::load_pad_buttons([](const std::string& k) { return read_setting(k); });
                            input::set_settings(input_settings_from([](const char* k) { return read_setting(k); }));
                            settings_changed = true;
                            g_paused = false;
                            SDL_RaiseWindow(window);
                        }
                    } else if (vk == 0x75 || vk == 0x76) {
                        if (!ev.key.repeat) textwin::hotkey(unsigned(vk));
                    } else if (vk == 0x72) {  // F3: the debug overlay
                        if (!ev.key.repeat) g_debug_overlay = !g_debug_overlay;
                    } else if (vk == 0x78) {
                        shot_request = true;
                    } else if (vk == 0x7A || (vk == 0x0D && (ev.key.mod & SDL_KMOD_ALT))) {
                        if (!ev.key.repeat) {
                            const bool full = !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
                            SDL_SetWindowFullscreen(window, full);
                            write_setting("window", full ? "fullscreen" : "windowed");
                        }
                    } else {
                        if (vk == 0x09 && !ev.key.repeat) turbo = g_ff_toggle ? !turbo : true;
                        if (const int m = input::key_to_mask(vk)) {
                            input::note_keyboard();
                            mouse_mode = false;
                            show_cursor(false);
                            held |= m;
                        }
                    }
                    break;
                }
                case SDL_EVENT_KEY_UP: {
                    if (ev.key.key == SDLK_AC_BACK) {
                        touch.release(64);
                        break;
                    }
                    const int vk = virtual_key(ev.key.key);
                    if (vk == 0x09 && !g_ff_toggle) turbo = false;
                    held &= ~input::key_to_mask(vk);
                    break;
                }
                case SDL_EVENT_MOUSE_MOTION:
                    mouse_x = int(ev.motion.x * density);
                    mouse_y = int(ev.motion.y * density);
                    show_cursor(true);
                    mouse_mode = true;
                    break;
                case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    mouse_x = int(ev.button.x * density);
                    mouse_y = int(ev.button.y * density);
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        if (!contains(fitted_viewport(g_client_w, g_client_h), mouse_x, mouse_y)) break;
                        mouse_cancelled = false;
                        mouse_down = 1;
                    } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                        mouse_right_click = true;
                    }
                    mouse_mode = true;
                    show_cursor(true);
                    break;
                case SDL_EVENT_MOUSE_BUTTON_UP:
                    if (ev.button.button == SDL_BUTTON_LEFT) mouse_down = 0;
                    break;
                case SDL_EVENT_MOUSE_WHEEL:
                    mouse_wheel += int(ev.wheel.y);
                    mouse_mode = true;
                    show_cursor(true);
                    break;
                case SDL_EVENT_WINDOW_FOCUS_LOST:
                    touch.clear();
                    held = 0;
                    mouse_down = 0;
                    mouse_right_click = false;
                    mouse_wheel = 0;
                    mouse_cancelled = true;
                    turbo = false;
                    break;
                case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                case SDL_EVENT_WINDOW_EXPOSED:
                    cursor_size = 0;
                    redraw = true;
                    break;
                case SDL_EVENT_WINDOW_MOVED:
                    if (!(SDL_GetWindowFlags(window) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED))) {
                        write_setting("wx", std::to_string(ev.window.data1));
                        write_setting("wy", std::to_string(ev.window.data2));
                    }
                    break;
                case SDL_EVENT_WINDOW_RESIZED:
                    if (!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN)) {
                        write_setting("ww", std::to_string(ev.window.data1));
                        write_setting("wh", std::to_string(ev.window.data2));
                    }
                    break;
                default:
                    break;
            }
        }
        int pw = 0, ph = 0;
        SDL_GetWindowSizeInPixels(window, &pw, &ph);
        g_client_w = pw;
        g_client_h = ph;
        touch.resize(pw, ph);
        touch.update();
        if (Touch::wanted() && touch.stale()) redraw = true;
        if (settings_changed.exchange(false)) {
            apply_settings(*gpu, window);
            if (Touch::wanted()) touch.configure();
            redraw = true;
        }
        if (hide_cursor_request.exchange(false)) show_cursor(false);
        // Idle hiding is only visual: mouse_mode and the pointer position the scripts read are left as they are, so a
        // menu keeps its pointer selection and the arrow comes back where it was at the next motion.
        const Uint64 idle_ms = Uint64(g_cursor_idle_ms.load());
        if (cursor_shown && idle_ms && !mouse_down && SDL_GetTicks() - cursor_moved > idle_ms) show_cursor(false);
        // The game's arrow as the system cursor, at the size of the picture.
        const Viewport view = fitted_viewport(pw, ph);
        if (cursor_art::has_source() && (cursor_art_new.exchange(false) || cursor_size != cursor_art::size_for(view.height))) {
            cursor_size = cursor_art::size_for(view.height);
            cursor_art::Art art = cursor_art::make(cursor_size);
            if (SDL_Surface* s = SDL_CreateSurfaceFrom(art.size, art.size, SDL_PIXELFORMAT_RGBA32, art.rgba.data(), art.size * 4)) {
                if (SDL_Cursor* made = SDL_CreateColorCursor(s, art.hot_x, art.hot_y)) {
                    SDL_SetCursor(made);
                    if (cursor) SDL_DestroyCursor(cursor);
                    cursor = made;
                }
                SDL_DestroySurface(s);
            }
        }
        std::shared_ptr<const Scene> scene;
        {
            std::unique_lock<std::mutex> lk(scene_mutex);
            scene_ready.wait_for(lk, std::chrono::milliseconds(redraw ? 0 : 8), [] { return pending_scene != nullptr || quit; });
            scene.swap(pending_scene);
        }
        if (scene) {
            Scene viewed = Graphics::view_scene(*scene);
            {  // frames shown per second, for the counter and the overlay
                static Uint64 from = SDL_GetTicks();
                static int counted = 0;
                ++counted;
                if (SDL_GetTicks() - from >= 1000) {
                    shown_fps = counted * 1000.0 / double(SDL_GetTicks() - from);
                    counted = 0;
                    from = SDL_GetTicks();
                }
            }
            if (g_show_fps || g_debug_overlay) {
                int rw = 0, rh = 0;
                gpu->render_size(rw, rh);
                append_overlay(viewed, shown_fps, rw, rh);
            }
            gpu->draw_scene(viewed);
            shown = scene;
            redraw = true;
            static const char* spec = std::getenv("AMG_GPU_SHOT");  // "TICK:FILE": the scene as the GPU drew it (test aid)
            static bool done = false;
            if (spec && !done) {
                const std::string s = spec;
                const size_t colon = s.find(':');
                std::vector<uint8_t> px;
                int w = 0, h = 0;
                if (colon != std::string::npos && latest_tick.load() >= std::atoll(s.c_str()) && gpu->read_scene_scaled(px, w, h)) {
                    Graphics::write_png(s.substr(colon + 1), px, w, h);
                    done = true;
                }
            }
        }
        textwin::pump();
        if (!redraw || (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED)) continue;
        gpu->present(pw, ph);
        if (Touch::wanted()) touch.draw(*gpu);
        {  // AMG_WINDOW_SHOT=TICK:FILE: the window as presented, with the filter and screen shape (test aid)
            static const char* spec = std::getenv("AMG_WINDOW_SHOT");
            static bool done = false;
            if (spec && !done) {
                const std::string s = spec;
                const size_t colon = s.find(':');
                std::vector<uint8_t> px;
                if (colon != std::string::npos && latest_tick.load() >= std::atoll(s.c_str()) && gpu->read_window(px, pw, ph)) {
                    Graphics::write_png(s.substr(colon + 1), px, pw, ph);
                    done = true;
                }
            }
        }
        SDL_GL_SwapWindow(window);
        redraw = false;
    }
    textwin::stop();
    std::_Exit(0);  // script threads are parked on their baton; do not unwind them (as win_main.cpp)
}
