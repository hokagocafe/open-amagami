#include "game_import.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <vector>

#include "datapath.hpp"
#include "paths.hpp"
#include "ui_text.hpp"

namespace amg {

namespace {

namespace fs = std::filesystem;

struct Item {
    std::string from, to;  // `to` is relative to the destination
    uint64_t size = 0;
};

// What the port reads: the three data files, the executable, and everything in `sound/`.
std::vector<Item> plan(const std::string& src) {
    std::vector<Item> items;
    std::set<std::string> destinations;
    std::error_code ec;
    auto add = [&](const std::string& from, const std::string& to) {
        if (!fs::is_regular_file(from, ec) || !destinations.insert(to).second) return;
        Item it;
        it.from = from;
        it.to = to;
        it.size = uint64_t(fs::file_size(from, ec));
        items.push_back(std::move(it));
    };
    auto add_tree = [&](const std::string& folder, const std::string& destination) {
        if (!fs::is_directory(folder, ec)) return;
        for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            const std::string relative = it->path().lexically_relative(folder).generic_string();
            add(it->path().string(), destination + relative);
        }
    };
    add(data_file(src, "AMAGAMI.IMG"), "AMAGAMI.IMG");
    add(data_file(src, "SCENARIO.CPK"), "SCENARIO.CPK");
    add(data_file(src, "graph/GRAPH.CPK"), "graph/GRAPH.CPK");
    const std::string executable = vita_exe_file(src);
    if (!executable.empty()) {
        const bool prepared = fs::path(executable).filename() == "eboot_decrypted.elf";
        add(executable, prepared ? "extracted/eboot_decrypted.elf" : "eboot.bin");
    }
    add(data_file(src, "sce_sys/icon0.png"), "sce_sys/icon0.png");  // the home screen icon: the shortcuts and windows use it
    add_tree(src + "/patch/PCSG00291/sound", "sound/");
    add_tree(src + "/app/PCSG00291/sound", "sound/");
    add_tree(src + "/sound", "sound/");
    add_tree(src + "/extracted/sound", "sound/");
    add_tree(src + "/extracted/sound_wav", "extracted/sound_wav/");
    return items;
}

// The import's window (SDL, so the same on every system): a bar, what is being copied and how much; closing it cancels.
struct Progress {
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    bool cancelled = false;
    uint64_t last_ms = 0;
};

void open(Progress& p) {
    SDL_InitSubSystem(SDL_INIT_VIDEO);
    if (SDL_CreateWindowAndRenderer(ui::tr("Amagami: importing the game").c_str(), 520, 110, 0, &p.window, &p.renderer))
        SDL_SetRenderScale(p.renderer, 1.0f, 1.0f);
}

void show(Progress& p, uint64_t done, uint64_t total, const std::string& what) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev))
        if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED || ev.type == SDL_EVENT_QUIT) p.cancelled = true;
    if (!p.renderer || SDL_GetTicks() - p.last_ms < 50) return;
    p.last_ms = SDL_GetTicks();
    const int percent = total ? int(done * 100 / total) : 100;
    char line[96];
    std::snprintf(line, sizeof line, "%.2f / %.2f GB", double(done) / 1e9, double(total) / 1e9);
    SDL_SetWindowTitle(p.window, ui::fmt("Amagami: importing the game, {0} %", {std::to_string(percent)}).c_str());
    SDL_SetRenderDrawColor(p.renderer, 247, 246, 244, 255);
    SDL_RenderClear(p.renderer);
    SDL_SetRenderDrawColor(p.renderer, 40, 35, 62, 255);
    SDL_RenderDebugText(p.renderer, 16, 16, what.substr(0, 60).c_str());
    SDL_RenderDebugText(p.renderer, 16, 32, line);
    SDL_FRect frame{16, 60, 488, 22}, bar{18, 62, 484.f * float(percent) / 100.f, 18};
    SDL_RenderRect(p.renderer, &frame);
    SDL_SetRenderDrawColor(p.renderer, 46, 150, 90, 255);
    SDL_RenderFillRect(p.renderer, &bar);
    SDL_RenderPresent(p.renderer);
}

void close(Progress& p) {
    if (p.renderer) SDL_DestroyRenderer(p.renderer);
    if (p.window) SDL_DestroyWindow(p.window);
}

}  // namespace

std::string import_destination() {
    return paths::game_dir();
}

uint64_t import_size(const std::string& src) {
    uint64_t total = 0;
    for (const Item& it : plan(src)) total += it.size;
    return total;
}

std::string import_game(const std::string& src, const std::string& dst) {
    std::vector<Item> items = plan(src);
    uint64_t total = 0;
    for (const Item& it : items) total += it.size;
    std::error_code ec;
    fs::create_directories(dst, ec);
    const fs::space_info space = fs::space(dst, ec);
    if (!ec && space.available < total + (200ull << 20))
        return ui::fmt("There is not enough free space for the game's files (about {0} GB needed) in {1}.",
                       {std::to_string(total / 1000000000ull + 1), dst});
    Progress p;
    open(p);

    std::string result;
    uint64_t done = 0;
    std::vector<char> buffer(4 << 20);
    for (const Item& it : items) {
        std::string target = dst + "/" + it.to;
        fs::create_directories(fs::path(target).parent_path(), ec);
        if (fs::exists(target, ec) && uint64_t(fs::file_size(target, ec)) == it.size) {  // already imported
            done += it.size;
            show(p, done, total, it.to + ui::tr(" (already there)"));
            continue;
        }
        std::ifstream in(it.from, std::ios::binary);
        std::ofstream out(target + ".part", std::ios::binary | std::ios::trunc);
        if (!in || !out) {
            result = ui::fmt("Could not copy {0}. Check that your folder can be read and that the disk has room, then try again.", {it.to});
            break;
        }
        uint64_t left = it.size;
        while (left > 0) {
            size_t n = size_t(std::min<uint64_t>(left, buffer.size()));
            in.read(buffer.data(), std::streamsize(n));
            if (size_t(in.gcount()) != n) {
                result = ui::fmt("Could not read {0} from your copy. If the copy is damaged, copy the game's files again.", {it.to});
                break;
            }
            out.write(buffer.data(), std::streamsize(n));
            if (!out) {
                result = ui::fmt("Could not write {0} (is the disk full?).", {it.to});
                break;
            }
            left -= n;
            done += n;
            show(p, done, total, it.to);
            if (p.cancelled) {
                result = ui::tr("Cancelled.");
                break;
            }
        }
        in.close();
        out.close();
        if (!result.empty()) {
            fs::remove(target + ".part", ec);
            break;
        }
        fs::rename(target + ".part", target, ec);
        if (ec) {
            result = ui::fmt("Could not finish {0}. Check that the disk has room and that no other program is using the folder, then try again.", {it.to});
            break;
        }
    }
    close(p);
    return result;
}

}  // namespace amg
