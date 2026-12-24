#include "port_settings.hpp"

#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#elif defined(__ANDROID__)
#include "cp932.hpp"
#include "ui_text.hpp"
#else
#include <iconv.h>
#endif
#include <algorithm>
#include <map>
#include <vector>

namespace amg::port_settings {

std::function<std::string(const std::string&)> load;
std::function<void(const std::string&, const std::string&)> save;

namespace {

struct Row {
    const char* key;
    const char* label_en;
    std::vector<const char*> values;  // as written in config.txt; the first is the default
    std::vector<const char*> en;  // the names of the values
    const char* label_ja;         // the same in Japanese, for the Japanese layer (UTF-8); null to keep English
    std::vector<const char*> ja;
    int def = 0;                  // the index of the value used when none is stored (0: the first)
};

// The port's own screen (opened from the game's main menu, port/script/PortMain.scfs) shows the rows in tabs with the look
// of the game's Settings screen: at most four tabs (its tab bar has four places) of at most eight rows (its pages hold
// eight above "Defaults"). Every row of the table is in one tab.
struct Tab {
    const char* en;
    const char* ja;
    std::vector<const char*> keys;
};

const std::vector<Tab>& tab_table() {
    static const std::vector<Tab> table = {
        {"Display", "画面", {"window", "uiscale", "render", "filter", "aspect", "brightness", "gamma", "vsync"}},
        {"Controls", "操作", {"glyphs", "confirm", "fallback", "ffspeed", "ffmode", "cursorhide"}},
        {"System", "システム", {"fps", "splash", "launcher", "updates"}},
        {"Developer", "開発", {"devmenu", "gamedebug"}},
    };
    return table;
}

const std::vector<Row>& rows() {
    static const std::vector<Row> table = {
        {"uiscale", "Interface size", {"100", "90", "80", "70", "60", "50"}, {"100%", "90%", "80%", "70%", "60%", "50%"},
         "画面表示の大きさ", {}},
        {"render", "Render scale", {"auto", "1", "2", "3", "4"}, {"Auto", "1x", "2x", "3x", "4x"},
         "描画の解像度", {"自動", "1倍", "2倍", "3倍", "4倍"}},
        {"filter", "Screen filter", {"smooth", "sharp", "pixels", "bicubic", "lanczos", "sharpen"},
         {"Smooth", "Sharp", "Pixels", "Bicubic", "Lanczos", "Sharpen"},
         "画面フィルター", {"なめらか", "シャープ", "ドット", "バイキュービック", "ランチョス", "鮮明"}},
        {"aspect", "Screen shape", {"fit", "fill", "stretch", "whole", "blur"}, {"Fit", "Fill", "Stretch", "Whole", "Fit, blurred edges"},
         "画面の形", {"収める", "埋める", "引き伸ばし", "全体", "収める(ぼかし)"}},
        {"glyphs", "Button pictures", {"auto", "playstation", "xbox", "keyboard"}, {"Auto", "PlayStation", "Xbox", "Keyboard"},
         "ボタンの絵", {"自動", "PS", "Xbox", "キーボード"}},  // full-width Latin is wide on this layer: "PlayStation" overflows
        {"confirm", "Confirm button", {"auto", "south", "east"},
         {"Auto", "South", "East"}, "決定ボタン", {"自動", "下", "右"}},
        // Fast forward (Tab, or the pad's button bound to it): how fast, and whether Tab is held or pressed once to turn it
        // on and again to turn it off.
        {"ffspeed", "Fast forward speed", {"max", "2", "4", "8"}, {"As fast as possible", "2x", "4x", "8x"},
         "早送りの速さ", {"最大", "2倍", "4倍", "8倍"}},
        {"ffmode", "Fast forward key", {"hold", "toggle"}, {"Hold", "Press to turn on and off"},
         "早送りキー", {"押している間", "押すたびに切替"}},
        // The mouse cursor hides itself after this long without mouse motion (it comes back when the mouse moves).
        {"cursorhide", "Hide idle cursor", {"3", "10", "off"}, {"After 3 seconds", "After 10 seconds", "Never"},
         "カーソルを隠す", {"3秒後", "10秒後", "隠さない"}},
        {"fallback", "Unknown pad", {"playstation", "xbox"}, {"PlayStation", "Xbox"}, "不明なパッド", {"PS", "Xbox"}},
        {"window", "Window mode", {"windowed", "fullscreen"}, {"Windowed", "Full screen"},
         "ウィンドウ表示", {"ウィンドウ", "全画面"}},
        {"brightness", "Brightness", {"80", "90", "100", "110", "120", "130"}, {"80%", "90%", "100%", "110%", "120%", "130%"},
         "明るさ", {}, 2},
        {"gamma", "Gamma", {"0.8", "0.9", "1.0", "1.1", "1.2", "1.3"}, {"0.8", "0.9", "1.0", "1.1", "1.2", "1.3"}, "ガンマ", {}, 2},
        {"fps", "Frame counter", {"off", "on"}, {"Off", "On"}, "フレームカウンター", {"オフ", "オン"}},
        {"vsync", "Vertical sync", {"on", "off"}, {"On", "Off"}, "垂直同期", {"オン", "オフ"}},
        {"splash", "Splash screen", {"on", "off"}, {"On", "Off"}, "起動ロゴ", {"オン", "オフ"}},
        {"launcher", "Launcher at start", {"show", "skip"}, {"Show", "Skip (Shift shows it)"}, "起動時のランチャー", {"表示", "省略"}},
        {"updates", "Check for updates", {"on", "off"}, {"On", "Off"}, "更新の確認", {"オン", "オフ"}},
        // The game's leftover developer tools (B-8): the event menu n0sox_ev19A as an entry of the main menu, and the
        // game's own debug flag (GameParam.isDebug), which shows the mahjong's debug menus.
        {"devmenu", "Developer menu", {"off", "on"}, {"Off", "On"}, "開発メニュー", {"オフ", "オン"}},
        {"gamedebug", "Game debug flag", {"off", "on"}, {"Off", "On"}, "デバッグフラグ", {"オフ", "オン"}},
    };
    return table;
}

bool japanese_layer = false;
int row_pitch = 18;

// The game's text is Shift-JIS and its English too: Latin letters are the full-width ones (0x82xx), with the font drawing
// them at their natural width. Japanese rows are written in UTF-8 here and converted; without the Windows converter the
// rows stay in English (iconv does the same elsewhere).
std::string wide(const std::string& text) {
    static const char* const PUNCTUATION = " .,:/-()+!?&'%";
    static const unsigned char CODES[] = {0x40, 0x44, 0x43, 0x46, 0x5E, 0x7C, 0x69, 0x6A, 0x7B, 0x49, 0x48, 0x95, 0x66, 0x93};
    std::string out;
    for (char c : text) {
        unsigned char lead = 0x81, trail = 0x40;
        if (c >= 'A' && c <= 'Z') lead = 0x82, trail = (unsigned char)(0x60 + (c - 'A'));
        else if (c >= 'a' && c <= 'z') lead = 0x82, trail = (unsigned char)(0x81 + (c - 'a'));
        else if (c >= '0' && c <= '9') lead = 0x82, trail = (unsigned char)(0x4F + (c - '0'));
        else if (const char* hit = c ? std::strchr(PUNCTUATION, c) : nullptr) trail = CODES[hit - PUNCTUATION];
        out += char(lead);
        out += char(trail);
    }
    return out;
}

// `utf8` as the game's text: ASCII letters full width, everything else Shift-JIS (code page 932).
std::string encode(const std::string& utf8) {
#ifdef _WIN32
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), nullptr, 0);
    std::wstring w(size_t(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), int(utf8.size()), w.data(), n);
    std::string out;
    for (wchar_t ch : w) {
        if (ch < 0x80) {
            out += wide(std::string(1, char(ch)));
            continue;
        }
        char two[4] = {};
        const int got = WideCharToMultiByte(932, 0, &ch, 1, two, sizeof two, nullptr, nullptr);
        out.append(two, size_t(got > 0 ? got : 0));
    }
    return out;
#elif defined(__ANDROID__)
    std::string out;
    for (wchar_t ch : ui::wide(utf8)) {
        if (ch < 0x80) {
            out += wide(std::string(1, char(ch)));
        } else if (const unsigned code = cp932::from_unicode(unsigned(ch))) {
            if (code > 0xFF) out += char(code >> 8);
            out += char(code & 0xFF);
        }
    }
    return out;
#else
    // The same conversion through iconv's CP932 (glibc has it), one character at a time so ASCII still goes full width.
    std::string out;
    iconv_t cd = iconv_open("CP932", "UTF-8");
    if (cd == (iconv_t)-1) return wide(utf8);
    for (size_t i = 0; i < utf8.size();) {
        const unsigned char c = (unsigned char)utf8[i];
        if (c < 0x80) {
            out += wide(std::string(1, char(c)));
            ++i;
            continue;
        }
        const size_t length = (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        char in[4] = {}, two[4] = {};
        std::memcpy(in, utf8.data() + i, std::min(length, utf8.size() - i));
        char* src = in;
        char* dst = two;
        size_t left = std::min(length, utf8.size() - i), room = sizeof two;
        if (iconv(cd, &src, &left, &dst, &room) != (size_t)-1) out.append(two, sizeof two - room);
        iconv(cd, nullptr, nullptr, nullptr, nullptr);
        i += length;
    }
    iconv_close(cd);
    return out;
#endif
}

std::map<std::string, std::string> memory;  // when there is no window to keep them

std::string current(const Row& r) {
    std::string v = load ? load(r.key) : (memory.count(r.key) ? memory[r.key] : "");
    for (const char* known : r.values)
        if (v == known) return v;
    return r.values[size_t(r.def)];
}

int index_of(const Row& r) {
    std::string v = current(r);
    for (size_t i = 0; i < r.values.size(); ++i)
        if (v == r.values[i]) return int(i);
    return 0;
}

}  // namespace

void set_layer(bool japanese, int pitch) {
    japanese_layer = japanese;
    row_pitch = pitch;
}
int pitch() { return row_pitch; }

namespace {

// The table's index of a row by its key (-1 if none).
int row_of(const char* key) {
    for (size_t i = 0; i < rows().size(); ++i)
        if (std::strcmp(rows()[i].key, key) == 0) return int(i);
    return -1;
}

const Row* row_at(int row) { return row >= 0 && row < int(rows().size()) ? &rows()[size_t(row)] : nullptr; }
const Tab* tab_at(int tab) { return tab >= 0 && tab < int(tab_table().size()) ? &tab_table()[size_t(tab)] : nullptr; }

std::string game_text(const char* en, const char* ja) { return japanese_layer && ja ? encode(ja) : wide(en); }

}  // namespace

std::string menu_label() { return game_text("Port options", "ポートの設定"); }

std::string dev_label() { return game_text("Developer menu", "開発メニュー"); }

bool is_on(const char* key) {
    const int row = row_of(key);
    return row >= 0 && current(rows()[size_t(row)]) == std::string("on");
}

std::string game_label(const char* en, const char* ja) { return game_text(en, ja); }
std::string game_ascii(const std::string& text) { return wide(text); }

bool game_debug() { return std::getenv("AMG_GAME_DEBUG") || is_on("gamedebug"); }

int tabs() { return int(tab_table().size()); }

std::string tab_title(int tab) {
    const Tab* t = tab_at(tab);
    return t ? game_text(t->en, t->ja) : "";
}

int tab_rows(int tab) {
    const Tab* t = tab_at(tab);
    return t ? int(t->keys.size()) : 0;
}

int tab_row(int tab, int at) {
    const Tab* t = tab_at(tab);
    return t && at >= 0 && at < int(t->keys.size()) ? row_of(t->keys[size_t(at)]) : -1;
}

std::vector<RowInfo> all_rows() {
    std::vector<RowInfo> out;
    for (const Row& r : rows()) {
        RowInfo info;
        info.key = r.key;
        info.label = r.label_en;
        for (const char* v : r.values) info.values.push_back(v);
        for (const char* n : r.en) info.names.push_back(n);
        info.index = index_of(r);
        out.push_back(std::move(info));
    }
    return out;
}

void set_value(const std::string& key, const std::string& value) {
    if (save) save(key, value);
    else memory[key] = value;
}

std::string label(int row) {
    const Row* r = row_at(row);
    return r ? game_text(r->label_en, r->label_ja) : "";
}

std::string text(int row) {
    const Row* r = row_at(row);
    if (!r) return "";
    const size_t value = size_t(index_of(*r));
    if (japanese_layer && r->label_ja) return encode(value < r->ja.size() ? r->ja[value] : r->en.at(value));
    return wide(r->en.at(value));
}

void step(int row, int direction) {
    const Row* r = row_at(row);
    if (!r) return;
    const int n = int(r->values.size());
    set_value(r->key, r->values[size_t(((index_of(*r) + direction) % n + n) % n)]);
}

void reset(int row) {
    if (const Row* r = row_at(row)) set_value(r->key, r->values[size_t(r->def)]);
}

}  // namespace amg::port_settings

