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

std::string exe_dir() {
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

// Everything beside the program on Windows (D-048). Off Windows, the playable program (use_user_folder) keeps it in the
// freedesktop data folder, $XDG_DATA_HOME/open-amagami (~/.local/share/open-amagami), unless a portable.txt beside the program
// asks for portable-data/ there; the tools keep their relative names.
std::string base() {
    const std::string dir = exe_dir();
#ifdef _WIN32
    if (!dir.empty()) return join(dir, "portable-data");
#else
    if (g_user_folder) {
        std::error_code ec;
        if (!dir.empty() && std::filesystem::exists(dir + "/portable.txt", ec)) return join(dir, "portable-data");
        const std::string data = env("XDG_DATA_HOME"), home = env("HOME");
        if (!data.empty()) return data + "/open-amagami";
        if (!home.empty()) return home + "/.local/share/open-amagami";
    }
#endif
    return "";
}

}  // namespace

void use_user_folder() { g_user_folder = true; }

std::string legacy_dir(bool roaming) {
#ifdef _WIN32
    const std::string root = env(roaming ? "APPDATA" : "LOCALAPPDATA");
    if (!root.empty()) return root + "/open-amagami";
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
