#include "paths.hpp"

#include <cstdlib>
#include <filesystem>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace amg::paths {

namespace {

std::string env(const char* name) {
    const char* e = std::getenv(name);
    return e && *e ? e : "";
}

std::string join(const std::string& a, const char* b) { return a.empty() ? std::string(b) : a + "/" + b; }

}  // namespace

namespace {
std::string g_program_dir, g_data_dir;  // set_folders
}

void set_folders(const std::string& program, const std::string& data) {
    g_program_dir = program;
    g_data_dir = data;
}

std::string exe_dir() {
    if (!g_program_dir.empty()) return g_program_dir;
#ifdef _WIN32
    char path[MAX_PATH] = {};
    if (!GetModuleFileNameA(nullptr, path, MAX_PATH)) return "";
    std::string dir = path;
    return dir.substr(0, dir.find_last_of(std::string("/") + char(92)));
#else
    char path[4096] = {};
    ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);
    if (n <= 0) return "";
    std::string dir(path, size_t(n));
    return dir.substr(0, dir.find_last_of('/'));
#endif
}

namespace {

bool g_user_folder = false;

// Everything beside the program (D-048), on every system: portable-data/ next to the executable. Off Windows only the playable
// program (use_user_folder) does so; the tools keep their relative names. v0.4.0 kept the Linux data in the freedesktop folder
// ($XDG_DATA_HOME/open-amagami); legacy_dir(true) names it so that the first start copies it here.
std::string base() {
    if (!g_data_dir.empty()) return g_data_dir;
    const std::string dir = exe_dir();
#ifdef _WIN32
    if (!dir.empty()) return join(dir, "portable-data");
#else
    if (g_user_folder && !dir.empty()) return join(dir, "portable-data");
#endif
    return "";
}

}  // namespace

void use_user_folder() { g_user_folder = true; }

std::string legacy_dir(bool roaming) {
#ifdef _WIN32
    const std::string root = env(roaming ? "APPDATA" : "LOCALAPPDATA");
    if (!root.empty()) return root + "/open-amagami";
#else
    if (roaming) {  // v0.4.0 on Linux: settings, saves and the game copy all in one folder
        const std::string data = env("XDG_DATA_HOME"), home = env("HOME");
        if (!data.empty()) return data + "/open-amagami";
        if (!home.empty()) return home + "/.local/share/open-amagami";
    }
#endif
    (void)roaming;
    return "";
}

std::string config_file() {
    const std::string b = base();
    return b.empty() ? "" : b + "/config.ini";
}

std::string save_dir() {
    const std::string b = base();
    return b.empty() ? "save" : b + "/save";
}

std::string game_dir() {
    const std::string b = base();
    return b.empty() ? "" : b + "/game";
}

std::string log_dir() {
    const std::string b = base();
    return b.empty() ? "" : b + "/logs";
}

}  // namespace amg::paths
