// See text_extract.hpp. Reads the character items of a Scene (DrawItem::char_code).
#include "text_extract.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#elif defined(__ANDROID__)
#include "../cp932.hpp"
#else
#include <iconv.h>
#endif

namespace amg::textwin {

namespace {

void append_utf8(std::string& out, unsigned cp) {
    if (cp < 0x80) out += char(cp);
    else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63)); }
    else { out += char(0xF0 | (cp >> 18)); out += char(0x80 | ((cp >> 12) & 63)); out += char(0x80 | ((cp >> 6) & 63)); out += char(0x80 | (cp & 63)); }
}

unsigned sjis_to_cp(int code) {
#ifdef _WIN32
    char bytes[2];
    int n = 0;
    if (code > 0xFF) bytes[n++] = char((code >> 8) & 0xFF);
    bytes[n++] = char(code & 0xFF);
    wchar_t w[2] = {0, 0};
    if (MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, bytes, n, w, 2) == 1) return w[0];
#elif defined(__ANDROID__)
    return code < 0x80 ? unsigned(code) : cp932::to_unicode(unsigned(code));
#else
    static iconv_t cd = iconv_open("UTF-32LE", "CP932");  // glibc's table: the same mapping as Windows code page 932
    if (cd == iconv_t(-1)) return 0;
    char bytes[2];
    size_t n = 0;
    if (code > 0xFF) bytes[n++] = char((code >> 8) & 0xFF);
    bytes[n++] = char(code & 0xFF);
    unsigned char out[8] = {};
    char* in = bytes;
    char* o = reinterpret_cast<char*>(out);
    size_t left = n, room = sizeof out;
    iconv(cd, nullptr, nullptr, nullptr, nullptr);
    if (iconv(cd, &in, &left, &o, &room) != size_t(-1) && left == 0 && room == 4)
        return unsigned(out[0]) | unsigned(out[1]) << 8 | unsigned(out[2]) << 16 | unsigned(out[3]) << 24;
#endif
    return 0;
}

struct Ch {
    unsigned cp;
    double x, y, adv;  // centre, and the width of its cell in script units
    std::string ruby;  // set on the last character of the word the ruby belongs to
};

bool is_kanji(unsigned cp) {
    return (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) || cp == 0x3005 || (cp >= 0xF900 && cp <= 0xFAFF);
}

constexpr double CELL = 17.0;    // the advance of a full-size character (TextWindow.scfs)
constexpr double LINE_Y = 26.0;  // the lines are 26 apart

// A speaker's name is padded with ideographic spaces to three cells ("　橘　「...", "七　咲「..."): for a line that opens
// with such a name (an opening bracket within the first six characters), the padding goes.
std::string strip_name_padding(const std::string& line) {
    static const std::string SPACE = "\xE3\x80\x80";  // U+3000
    static const char* OPENERS[] = {"\xE3\x80\x8C", "\xEF\xBC\x88", "\xE3\x80\x8E"};  // 「 （ 『
    size_t chars = 0, i = 0;
    while (i < line.size() && chars <= 6) {
        for (const char* o : OPENERS)
            if (line.compare(i, 3, o) == 0 && chars > 0) {
                std::string head, rest = line.substr(i);
                if (chars * 3 != i) return line;  // not all three-byte characters: leave it
                for (size_t k = 0; k < i; k += 3)
                    if (line.compare(k, 3, SPACE) != 0) head += line.substr(k, 3);
                return head + rest;
            }
        i += (unsigned char)line[i] < 0x80 ? 1 : (unsigned char)line[i] < 0xE0 ? 2 : 3;
        ++chars;
    }
    return line;
}

std::string line_text(std::vector<Ch>& line, std::vector<Ch> r, std::string& loose) {
    std::sort(line.begin(), line.end(), [](const Ch& a, const Ch& b) { return a.x < b.x; });
    // Ruby (TextWindow.rubi): its characters are spread evenly over the width of the word below, starting at its left edge. So
    // each ruby character belongs to the unit under it: a run of kanji side by side, or any other single character.
    std::sort(r.begin(), r.end(), [](const Ch& a, const Ch& b) { return a.x < b.x; });
    struct Unit {
        size_t first, last;
        double x0, x1;
        std::string ruby;
    };
    std::vector<Unit> units;
    for (size_t k = 0; k < line.size(); ++k) {
        const bool join = !units.empty() && is_kanji(line[k].cp) && is_kanji(line[units.back().last].cp) &&
                          line[k].x - line[k - 1].x < line[k - 1].adv * 1.5;
        if (join) {
            units.back().last = k;
            units.back().x1 = line[k].x + line[k].adv / 2;
        } else {
            units.push_back({k, k, line[k].x - line[k].adv / 2, line[k].x + line[k].adv / 2, {}});
        }
    }
    std::string stray;
    for (const Ch& c : r) {
        Unit* home = nullptr;
        for (Unit& u : units)
            if (c.x >= u.x0 - 1 && c.x <= u.x1 + 1) home = &u;
        std::string t;
        append_utf8(t, c.cp);
        (home ? home->ruby : stray) += t;
    }
    if (!stray.empty()) loose += (loose.empty() ? "" : " ") + stray;
    Unit* tail = nullptr;  // a word of katakana or kana with ruby is one unit per character: join them
    for (Unit& u : units) {
        if (u.ruby.empty()) continue;
        if (tail && u.first == tail->last + 1 && !is_kanji(line[tail->first].cp) && !is_kanji(line[u.first].cp)) {
            tail->last = u.last;
            tail->ruby += u.ruby;
            u.ruby.clear();
        } else {
            tail = &u;
        }
    }
    for (const Unit& u : units)
        if (!u.ruby.empty()) line[u.last].ruby = u.ruby;
    std::string out;
    for (size_t k = 0; k < line.size(); ++k) {
        if (k > 0 && line[k].x - line[k - 1].x > line[k - 1].adv * 1.5) out += ' ';  // a gap: a space, a column
        append_utf8(out, line[k].cp);
        if (!line[k].ruby.empty()) out += "(" + line[k].ruby + ")";
    }
    return strip_name_padding(out);
}

}  // namespace

std::string sjis_to_utf8(int code) {
    std::string out;
    unsigned cp = sjis_to_cp(code);
    if (!cp) return "?";
    append_utf8(out, cp);
    return out;
}

std::string to_halfwidth(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = (unsigned char)s[i];
        if (c == 0xEF && i + 2 < s.size() && (unsigned char)s[i + 1] >= 0xBC && (unsigned char)s[i + 1] <= 0xBD) {
            unsigned cp = ((c & 0x0Fu) << 12) | ((unsigned(s[i + 1]) & 0x3Fu) << 6) | (unsigned(s[i + 2]) & 0x3Fu);
            if (cp >= 0xFF01 && cp <= 0xFF5E) { out += char(cp - 0xFF01 + 0x21); i += 3; continue; }
        }
        if (c == 0xE3 && i + 2 < s.size() && (unsigned char)s[i + 1] == 0x80 && (unsigned char)s[i + 2] == 0x80) { out += ' '; i += 3; continue; }
        out += s[i++];
    }
    return out;
}

std::string extract_text(const Scene& scene) {
    struct Layer {
        std::vector<Ch> big, tiny;
    };
    std::map<int64_t, Layer> layers;
    for (const DrawItem& it : scene.items) {
        if (it.char_code < 0 || it.alpha < 0.9) continue;  // a page fading in or out is not on screen yet (or any more)
        const unsigned cp = sjis_to_cp(it.char_code);
        if (!cp) continue;
        const double sx = std::fabs(it.scale[0]), sy = std::fabs(it.scale[1]);
        Ch c{cp, it.centre[0], it.centre[1], CELL * sx, {}};
        (sy < 0.75 ? layers[it.layer].tiny : layers[it.layer].big).push_back(c);
    }
    std::string out;
    for (auto& entry : layers) {
        Layer& l = entry.second;
        std::vector<Ch> big = l.big;
        std::sort(big.begin(), big.end(), [](const Ch& a, const Ch& b) { return a.y < b.y; });
        std::string block, loose;
        double prev_y = -1e9;
        for (size_t i = 0; i < big.size();) {
            size_t j = i;
            while (j + 1 < big.size() && big[j + 1].y - big[i].y < 8) ++j;
            std::vector<Ch> line(big.begin() + long(i), big.begin() + long(j) + 1);
            double y = 0;
            for (auto& c : line) y += c.y;
            y /= double(line.size());
            std::vector<Ch> rb;
            for (const Ch& s : l.tiny)
                if (s.y < y && y - s.y < 24) rb.push_back(s);  // above this line
            if (!block.empty()) block += (y - prev_y > LINE_Y * 1.6) ? "\n\n" : "\n";
            block += line_text(line, rb, loose);
            prev_y = y;
            i = j + 1;
        }
        if (big.empty()) {  // only tiny characters: they are the text
            std::sort(l.tiny.begin(), l.tiny.end(), [](const Ch& a, const Ch& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
            for (const Ch& s : l.tiny) append_utf8(block, s.cp);
        }
        if (!loose.empty()) block += "\nルビ: " + loose;
        if (!block.empty()) out += (out.empty() ? "" : "\n\n") + block;
    }
    return out;
}

namespace {

// The text without its ruby brackets, to compare a page with the same page a few frames later.
std::string without_ruby(const std::string& s) {
    std::string out;
    int depth = 0;
    for (char c : s) {
        if (c == '(') ++depth;
        else if (c == ')' && depth > 0) --depth;
        else if (depth == 0) out += c;
    }
    return out;
}

std::vector<std::string> split_lines(const std::string& s) {
    std::vector<std::string> lines;
    size_t from = 0;
    while (true) {
        size_t nl = s.find('\n', from);
        lines.push_back(s.substr(from, nl == std::string::npos ? std::string::npos : nl - from));
        if (nl == std::string::npos) break;
        from = nl + 1;
    }
    return lines;
}

}  // namespace

// Lines [emitted_, upto) of the current text go to the history, except lines among the last few kept (a page that scrolls
// or fades shows the same lines again).
void TextTracker::emit(size_t upto) {
    const std::vector<std::string> lines = split_lines(current_);
    upto = std::min(upto, lines.size());
    std::string out;
    bool gap = false;
    uint64_t tag = 0;
    auto flush = [&] {
        if (out.empty()) return;
        if (history_tagged) history_tagged(out, tag);
        else if (history) history(out);
        out.clear();
    };
    for (size_t i = emitted_; i < upto; ++i) {
        if (lines[i].empty()) { gap = !out.empty(); continue; }
        if (std::find(recent_.begin(), recent_.end(), lines[i]) != recent_.end()) continue;
        const uint64_t t = tag_of(lines, i);
        if (!out.empty() && t != tag) flush(), gap = false;
        tag = t;
        out += (out.empty() ? "" : gap ? "\n\n" : "\n") + lines[i];
        gap = false;
        recent_.push_back(lines[i]);
        if (recent_.size() > 8) recent_.pop_front();
    }
    if (upto > emitted_) emitted_ = upto;
    flush();
}

// A mark covers its line and the ones after it up to the one that closes the speech (」 or ）): what follows in the same
// box is someone else's line or narration.
uint64_t TextTracker::tag_of(const std::vector<std::string>& lines, size_t line) const {
    const std::pair<size_t, uint64_t>* mark = nullptr;
    for (const auto& m : marks_)
        if (m.first <= line) mark = &m;
    if (!mark) return 0;
    for (size_t j = mark->first; j < line && j < lines.size(); ++j)
        if (lines[j].find("\xE3\x80\x8D") != std::string::npos || lines[j].find("\xEF\xBC\x89") != std::string::npos) return 0;
    return mark->second;
}

void TextTracker::mark(uint64_t tag, int64_t tick) {
    // The next line: after the last line with text (a line being typed when the voice starts is the voice's own only if
    // it began this frame, which feed sees afterwards).
    const std::vector<std::string> lines = split_lines(current_);
    for (size_t i = 0; i < lines.size() && i < line_ticks_.size(); ++i) {
        if (!lines[i].empty() && tick - line_ticks_[i] <= MARK_LEAD) {
            marks_.emplace_back(i, tag);
            pending_tag_ = 0;
            return;
        }
    }
    size_t next = 0;
    for (size_t i = 0; i < lines.size(); ++i)
        if (!lines[i].empty()) next = i + 1;
    pending_tag_ = tag;
    pending_line_ = next;
    pending_tick_ = tick;
}

void TextTracker::start_page() { ++page_; }

size_t TextTracker::last_line() const {
    const std::vector<std::string> lines = split_lines(current_);
    size_t last = 0;
    for (size_t i = 0; i < lines.size(); ++i)
        if (!lines[i].empty()) last = i;
    return last;
}

void TextTracker::update(const std::string& text, int64_t tick) {
    const bool changed = text != current_;
    if (changed) {
        // Typing makes the same text longer; anything else means the text before it was finished.
        const std::string old_plain = without_ruby(current_);
        if (!current_.empty() && without_ruby(text).compare(0, old_plain.size(), old_plain) != 0) {
            emit(SIZE_MAX);
            emitted_ = 0;
            marks_.clear();
            line_ticks_.clear();
            if (!text.empty()) start_page();  // a cleared screen is not a text: the next one that shows is
            pending_line_ = 0;
        } else if (current_.empty()) {
            start_page();
            pending_line_ = 0;
        }
        current_ = text;
        changed_at_ = tick;
        if (live) live(text);
        // A line shows when it first has text (a new page cleared the clocks above).
        const std::vector<std::string> lines = split_lines(current_);
        for (size_t i = 0; i < lines.size(); ++i) {
            if (i >= line_ticks_.size()) line_ticks_.push_back(lines[i].empty() ? -1 : tick);
            else if (line_ticks_[i] < 0 && !lines[i].empty()) line_ticks_[i] = tick;
        }
    }
    // A mark goes with the first text that shows or grows after it, within MARK_LEAD frames.
    if (pending_tag_) {
        if (changed && !current_.empty()) {
            marks_.emplace_back(pending_line_, pending_tag_);
            pending_tag_ = 0;
        } else if (tick - pending_tick_ > MARK_LEAD) {
            pending_tag_ = 0;  // a line with no text of its own (a sigh between scenes)
        }
    }
    if (!changed && !current_.empty()) {
        // Every line but the last (it may still be typed) after STABLE_FRAMES; the last after LAST_LINE_FRAMES.
        if (tick - changed_at_ >= LAST_LINE_FRAMES) {
            const std::vector<std::string> lines = split_lines(current_);
            if (lines.back().size() >= 9 || (lines.size() > 1 && lines.back().empty())) emit(SIZE_MAX);  // one or two characters: not yet
        } else if (tick - changed_at_ >= STABLE_FRAMES) emit(last_line());
    }
}

void TextTracker::feed(const Scene& scene, int64_t tick) { update(extract_text(scene), tick); }

void TextTracker::finish() { emit(SIZE_MAX); }

}  // namespace amg::textwin
