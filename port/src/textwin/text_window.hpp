// The text window (docs/technical/text-window.md): a second window with the game's on-screen text as plain, selectable
// text and a history of the lines, for a reader who looks words up. Off unless the launcher's General tab turns it on
// (textwin=on) or AMG_TEXT_WINDOW=1; not offered in the in-game options.
#pragma once
#include <cstdint>
#include <functional>
#include <string>

#include <SDL3/SDL_events.h>

#include "gfx.hpp"

namespace amg::textwin {

// A voice line as the history keeps it: what the game played on a speaker's channel while the text was on screen.
struct VoiceRef {
    uint64_t serial = 0;  // 0: none
    int device = -1, number = -1, volume = 100;
};

struct Hooks {
    std::function<std::string(const std::string&)> read_setting;                // config.ini
    std::function<void(const std::string&, const std::string&)> write_setting;  // config.ini
    std::function<VoiceRef()> last_voice;                                       // game thread: the last line started
    std::function<void(const VoiceRef&)> replay_voice;                          // main thread: plays it again
};

// True when AMG_TEXT_WINDOW=1 or config.ini has textwin=on.
bool wanted(const Hooks& hooks);

// Any thread, once: the tracker and the queue. The window itself is made by the first pump().
void start(const Hooks& hooks);

// Game thread, once per frame: follows the text and hands changes to the window through a queue. No-op before start().
void feed(const Scene& scene, int64_t tick);

// Main thread (the one that polls SDL events), every turn of its loop: makes, updates and draws the window.
void pump();

// Main thread: an event for the text window is handled and true returned; any other is left to the caller.
bool event(const SDL_Event& ev);

// Main thread, from the game window: F6 (0x75) copies the live text to the clipboard, F7 (0x76) shows or hides the window.
void hotkey(unsigned vk);

// Main thread, before the program ends: remembers the window's place and size.
void stop();

}  // namespace amg::textwin
