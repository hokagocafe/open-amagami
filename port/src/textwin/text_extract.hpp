// The text on the game's screen as plain Unicode, for the text window (docs/technical/text-window.md), which shows it so it
// can be selected, copied and looked up.
#pragma once
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "gfx.hpp"

namespace amg::textwin {

// The text drawn with the game's font in this scene, as UTF-8: one block per layer (blocks separated by a blank line),
// lines by y, characters by x, ruby in brackets after the word it sits above ("漢字(かんじ)"; ruby with no word under it
// goes on its own line after a "ルビ: " marker). Empty when no character is on screen.
std::string extract_text(const Scene& scene);

// One Shift-JIS code of the game (one byte or two) as UTF-8; "?" when it has no Unicode counterpart.
std::string sjis_to_utf8(int code);

// Full-width letters, digits and punctuation (U+FF01..U+FF5E) and the ideographic space as their half-width forms.
std::string to_halfwidth(const std::string& utf8);

// Follows the live text frame by frame. `live` is called at every change. `history` gets the lines of a page once they are
// done: every line but the last after STABLE_FRAMES frames without a change (the last may still be typed), the last after
// LAST_LINE_FRAMES, and all of it when the page is replaced or goes away. A line among the last 8 kept is not kept again
// (a page that scrolls or fades shows the same lines for a while).
class TextTracker {
public:
    static constexpr int STABLE_FRAMES = 20, LAST_LINE_FRAMES = 120;
    std::function<void(const std::string&)> live;
    std::function<void(const std::string&)> history;
    // As `history`, with the tag of the mark the lines fall under (0: none); the lines of one call share it.
    std::function<void(const std::string&, uint64_t tag)> history_tagged;
    void feed(const Scene& scene, int64_t tick);
    void finish();  // the end of the run: what is pending goes to the history
    // Before feed: something tagged (a voice line) starts now. It goes with the first line that showed in the last
    // MARK_LEAD frames (a voice starts a few frames after its text begins), or else with the next line to show, on this
    // page or the next one, within MARK_LEAD frames.
    void mark(uint64_t tag, int64_t tick);
    uint64_t page() const { return page_; }  // grows when a new text shows (not when the text is typed on)
    static constexpr int MARK_LEAD = 60;

private:
    void update(const std::string& text, int64_t tick);
    void emit(size_t upto);
    size_t last_line() const;
    std::string current_;
    size_t emitted_ = 0;  // lines of current_ already handled
    int64_t changed_at_ = 0;
    std::deque<std::string> recent_;
    uint64_t page_ = 0;
    std::vector<std::pair<size_t, uint64_t>> marks_;  // (first line, tag) on the current page, in line order
    uint64_t pending_tag_ = 0;                        // a mark not placed yet
    size_t pending_line_ = 0;
    int64_t pending_tick_ = 0;
    std::vector<int64_t> line_ticks_;  // when each line of current_ first showed
    uint64_t tag_of(const std::vector<std::string>& lines, size_t line) const;
    void start_page();
};

}  // namespace amg::textwin
