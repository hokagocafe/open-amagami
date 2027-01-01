// Built-in classes and headless stubs. Mirrors tools/scfvm_natives.py; the registration table
// (names, argument counts, class or instance side) comes from the executable, see
// docs/technical/natives.md. Behaviour is inferred and therefore a hypothesis until checked.
#ifndef _WIN32
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include "datapath.hpp"
#include <fstream>
#include <iterator>
#include <stdexcept>

#include "gfx.hpp"
#include "mouse_menus.hpp"
#include "paths.hpp"
#include "port_settings.hpp"
#include "vm.hpp"

namespace amg {

namespace {

StrObj* as_str(const Value& v) { return static_cast<StrObj*>(v.p.get()); }
ArrObj* as_arr(const Value& v) { return static_cast<ArrObj*>(v.p.get()); }
ObjObj* as_obj(const Value& v) { return static_cast<ObjObj*>(v.p.get()); }
ClassObj* as_cls(const Value& v) { return static_cast<ClassObj*>(v.p.get()); }
SymObj* as_sym(const Value& v) { return static_cast<SymObj*>(v.p.get()); }

bool is_number(const Value& v) { return v.tag == Tag::Int || v.tag == Tag::Float; }
double num(const Value& v) { return v.tag == Tag::Int ? double(v.i) : v.f; }

// --- Save files: the memory card as a folder (docs/technical/save.md) --------------------------
// Every file is a 16-byte header ("OASV", version, kind, payload length, CRC-32) followed by the
// exact bytes the script handed over. Writes go to a temporary file renamed over the old one.

constexpr int SAVE_SLOTS = 20, SAVE_HEAD_SIZE = 256;
enum SaveKind : uint16_t { KIND_SYSTEM = 0, KIND_HEAD = 1, KIND_BODY = 2 };
// Nonzero results of the primitives. The scripts only test `== 0`; the PS2 codes are unknown.
constexpr int SAVE_ERR_MISSING = -1, SAVE_ERR_BAD = -2, SAVE_ERR_IO = -3, SAVE_ERR_ARG = -4;

uint32_t crc32(const std::string& d) {
    uint32_t c = 0xFFFFFFFFu;
    for (unsigned char b : d) {
        c ^= b;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return ~c;
}

std::filesystem::path save_dir(const VM& vm) {
    if (!vm.save_dir.empty()) return std::filesystem::u8path(vm.save_dir);
    if (const char* e = std::getenv("AMG_SAVE_DIR"); e && *e) return e;
    return amg::paths::save_dir();
}

void put_le(std::string& s, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) s.push_back(char((v >> (8 * i)) & 0xFF));
}
uint32_t get_le(const std::string& s, size_t at, int n) {
    uint32_t v = 0;
    for (int i = 0; i < n; ++i) v |= uint32_t(uint8_t(s[at + i])) << (8 * i);
    return v;
}

// Reads a save file's payload: 0, SAVE_ERR_MISSING or SAVE_ERR_BAD.
int read_save(const std::filesystem::path& p, SaveKind kind, std::string& payload) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return SAVE_ERR_MISSING;
    std::string d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (d.size() < 16 || d.compare(0, 4, "OASV") != 0 || get_le(d, 4, 2) != 1 || get_le(d, 6, 2) != kind)
        return SAVE_ERR_BAD;
    if (d.size() != 16 + size_t(get_le(d, 8, 4))) return SAVE_ERR_BAD;
    payload = d.substr(16);
    return crc32(payload) == get_le(d, 12, 4) ? 0 : SAVE_ERR_BAD;
}

// Writes next to the final name, then renames over it, so a crash leaves the old file whole.
bool write_save(const std::filesystem::path& p, SaveKind kind, const std::string& payload) {
    std::string d = "OASV";
    put_le(d, 1, 2);
    put_le(d, kind, 2);
    put_le(d, uint32_t(payload.size()), 4);
    put_le(d, crc32(payload), 4);
    d += payload;
    std::error_code ec;
    std::filesystem::create_directories(p.parent_path(), ec);
    std::filesystem::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(d.data(), std::streamsize(d.size()));
        f.flush();
        if (!f) return false;
    }
    std::filesystem::rename(tmp, p, ec);  // replaces an existing file (MoveFileEx on Windows)
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

bool is_byte_array(VM& vm, const Value& v) {
    return v.tag == Tag::Arr && vm.class_of(v)->is_kind_of(vm.find_class("ByteArray"));
}

std::string bytes_of(const Value& v) {
    std::string s;
    for (auto& x : as_arr(v)->items) s.push_back(char(x.i & 0xFF));
    return s;
}

// Copies a payload into part of a script buffer, zero beyond it. A payload larger than the room
// fails rather than being cut.
int fill_buffer(const Value& v, const std::string& payload, size_t at = 0, size_t room = SIZE_MAX) {
    auto& items = as_arr(v)->items;
    if (at > items.size()) return SAVE_ERR_ARG;
    room = std::min(room, items.size() - at);
    if (payload.size() > room) return SAVE_ERR_BAD;
    for (size_t i = 0; i < room; ++i) items[at + i] = Value::integer(i < payload.size() ? uint8_t(payload[i]) : 0);
    return 0;
}

}  // namespace

std::string text_of(VM& vm, Thread& th, const Value& v) {
    switch (v.tag) {
        case Tag::Str: return as_str(v)->b;
        case Tag::Nil: return "nil";
        case Tag::True: return "true";
        case Tag::False: return "false";
        case Tag::Int: return std::to_string(v.i);
        case Tag::Float: {  // FIDELITY: read 0x81069544: "%f" of the 32-bit value
            char buf[64];
            std::snprintf(buf, sizeof buf, "%f", double(float(v.f)));
            return buf;
        }
        case Tag::Sym: return as_sym(v)->name;
        case Tag::Class: return as_cls(v)->name;
        case Tag::Arr: {
            std::string s = "[";
            bool first = true;
            for (auto& x : as_arr(v)->items) {
                if (!first) s += ", ";
                first = false;
                s += text_of(vm, th, x);
            }
            return s + "]";
        }
        case Tag::Obj: break;
    }
    Callable m = vm.lookup(v, vm.intern("toString"), 0);
    if (m && m.native_id != 1) {
        Value result = vm.call(v, m, {}, &th);
        if (result.tag == Tag::Str) return as_str(result)->b;
    }
    return "<" + as_obj(v)->cls->name + ">";
}

void install_natives(VM& vm) {
    auto cls_ = [&](const std::string& name) -> ClassObj* {
        ClassObj* c = vm.find_class(name);
        if (!c) throw std::runtime_error("built-in class " + name + " is not in the system image");
        return c;
    };
    for (const char* n : {"Object", "Class", "Interface", "Symbol", "String", "Array", "ByteArray", "UShortArray",
                          "Number", "Integer", "Float", "Boolean", "True", "False", "Nil", "Math", "System", "Thread",
                          "Throwable", "Exception", "Error"})
        vm.find_class(n);

    auto reg = [&](const char* cls, const char* name, int argc, NativeFn fn, bool class_side = false, int id = 0) {
        ClassObj* c = cls_(cls);
        Callable k;
        k.native = std::move(fn);
        k.native_id = id;
        (class_side ? c->cmethods : c->imethods)[VM::key(vm.intern(name), argc)] = std::move(k);
    };

#define NATIVE [](VM & vm, Thread & th, Value & r, std::vector<Value> & a) -> Value
#define UNUSED (void)vm; (void)th; (void)r; (void)a

    auto initialize = NATIVE {
        UNUSED;
        return r;
    };

    // --- Object, Nil ---------------------------------------------------------------------------
    reg("Object", "initialize", 0, initialize);
    reg("Object", "=", 1, NATIVE {
        UNUSED;
        return Value::boolean(same(r, a[0]));
    });
    reg("Object", "<>", 1, NATIVE {
        UNUSED;
        return Value::boolean(!same(r, a[0]));
    });
    reg("Object", "getClass", 0, NATIVE {
        UNUSED;
        Value v;
        ClassObj* c = vm.class_of(r);
        v.tag = Tag::Class;
        v.p = vm.classes.at(c->name);
        return v;
    });
    auto clone = NATIVE {
        UNUSED;
        if (r.tag == Tag::Obj) {
            Value c = vm.make_obj(as_obj(r)->cls);
            as_obj(c)->iv = as_obj(r)->iv;
            as_obj(c)->message = as_obj(r)->message;
            return c;
        }
        if (r.tag == Tag::Str) return vm.make_str(as_str(r)->b);
        if (r.tag == Tag::Arr) return vm.make_arr(as_arr(r)->cls, as_arr(r)->items);
        return r;
    };
    reg("Object", "clone", 0, clone);
    reg("Object", "toString", 0, NATIVE {
        UNUSED;
        if (r.tag == Tag::Obj) return vm.make_str(as_obj(r)->cls->name);  // engine (0x119F90)
        return vm.make_str(text_of(vm, th, r));
    }, false, 1);
    reg("Object", "hashCode", 0, NATIVE {
        UNUSED;
        if (r.tag == Tag::Int) return r;
        return Value::integer(r.p ? int64_t(r.p->serial & 0x3FFFFFFF) : 0);
    });
    auto sleep = NATIVE {
        UNUSED;
        th.sleep(a[0].tag == Tag::Int ? a[0].i : 1);
        return r;
    };
    reg("Object", "sleep", 1, sleep);
    // Debug_choice(labels, start): the chooser of the developer menu n0sox_ev19A, defined by no script of the disc
    // (docs/technical/unused-scenes.md). Step one of B-8a: it answers the index in AMG_DEBUG_CHOICE (else `start`),
    // clamped to the list, so that the menu's own code runs and the scene it picks can be played; the list with a
    // cursor is the next step.
    // The developer menu prints its title with `FS0.':'("Ti0...")`, the console build's debug text on the layer; the
    // Vita image's BackGround has no such method. A no-op that answers the layer, so the chain of calls goes on.
    if (vm.find_class("BackGround")) reg("BackGround", ":", 1, NATIVE { UNUSED; return r; });
    if (vm.find_class("Calender")) { reg("Calender", "clear", 0, NATIVE { UNUSED; return r; }); reg("Calender", "hide", 0, NATIVE { UNUSED; return r; }); }
    // Without AMG_DEBUG_CHOICE the list is shown: PortDebug.choose (port/script/PortDebug.scfs), the game's own choice
    // window paged four labels at a time, run in this thread (it waits for the player as a scene's choice does).
    reg("Object", "Debug_choice", 2, NATIVE {
        UNUSED;
        long long k = a[1].tag == Tag::Int ? a[1].i : 0;
        long long n = a[0].tag == Tag::Arr ? (long long)as_arr(a[0])->items.size() : 0;
        const bool port = vm.sources.count("PortDebug") && vm.find_class("PortDebug") && a[0].tag == Tag::Arr;
        Value port_cls;
        if (port) {
            port_cls.tag = Tag::Class;
            port_cls.p = vm.classes.at("PortDebug");
        }
        // Started from the main menu, the list has one more entry at its end: the port's scene picker (B-8d).
        const bool picker = port && vm.debug_menu_used;
        Value labels = a[0];
        if (picker) {
            std::vector<Value> items = as_arr(a[0])->items;
            items.push_back(vm.make_str(amg::port_settings::game_label("Any scene", "全シーン")));
            labels = vm.make_arr(vm.find_class("Array"), items);
        }
        // AMG_DEBUG_CHOICE=a,b,...: one answer per call, the last one repeated (22,0: reset, then the first scene). With
        // the picker, its index (24) takes the scene in AMG_DEBUG_PICK.
        const char* e = std::getenv("AMG_DEBUG_CHOICE");
        static size_t calls = 0;
        if (e) {
            std::string list = e;
            size_t at = 0;
            for (size_t i = 0; i < calls && list.find(',', at) != std::string::npos; ++i) at = list.find(',', at) + 1;
            k = std::atoll(list.c_str() + at);
            ++calls;
        } else if (port) {
            Value got = vm.send(th, port_cls, "choose", {labels, Value::integer(k)});
            if (got.tag == Tag::Int) k = got.i;
        }
        if (picker && k == n) {
            // The picker: its answer is run after this menu's chain ends (the chain loop below), and the menu answers its
            // own "exit" so that the chain ends at once. Nothing picked (its "exit"): the menu comes back.
            vm.debug_pick.clear();
            if (e) {
                if (const char* p = std::getenv("AMG_DEBUG_PICK")) vm.debug_pick = p;
            } else {
                Value got = vm.send(th, port_cls, "pickScene", {});
                if (got.tag == Tag::Str) vm.debug_pick = as_str(got)->b;
            }
            vm.debug_menu_exit = false;
            return Value::integer(n - 1);
        }
        if (k < 0) k = 0;
        if (n > 0 && k >= n) k = n - 1;
        vm.debug_menu_exit = n > 0 && k == n - 1;
        // "Reset parameters" (the next to last entry): the menu then calls initLevel on K2X_Script's class variables 17 to
        // 24, the eight heroines of an older layout of that class; in the shipped images those slots hold stage layers,
        // the narrator, the player and three heroines. The port resets the eight heroines here, by Heroine.getObj, and
        // the stale calls on the other objects are no-ops (below).
        if (n >= 4 && k == n - 2) {
            if (ClassObj* hero = vm.find_class("Heroine")) {
                Value cls;
                cls.tag = Tag::Class;
                cls.p = vm.classes.at("Heroine");
                (void)hero;
                for (int i = 0; i < 8; ++i) {
                    Value h = vm.send(th, cls, "getObj", {Value::integer(i)});
                    if (h.tag == Tag::Obj) vm.send(th, h, "initLevel", {});
                }
            }
        }
        return Value::integer(k);
    });
    for (const char* cls : {"StageSet", "Character"})
        if (vm.find_class(cls)) reg(cls, "initLevel", 0, NATIVE { UNUSED; return r; });
    reg("Object", "isKindOf", 1, NATIVE {
        UNUSED;
        return Value::boolean(a[0].tag == Tag::Class && vm.class_of(r)->is_kind_of(as_cls(a[0])));
    });
    auto perform = NATIVE {
        UNUSED;
        static const bool trace = std::getenv("AMG_VOICE_LOG") != nullptr;
        if (trace && as_sym(a[0])->name.rfind("inlineCom", 0) == 0)
            std::fprintf(stderr, "inline %s on %s\n", as_sym(a[0])->name.c_str(), r.tag == Tag::Obj ? as_obj(r)->cls->name.c_str() : "?");
        return vm.send(th, r, as_sym(a[0])->name, std::vector<Value>(a.begin() + 1, a.end()));
    };
    reg("Object", "perform", 1, perform);
    reg("Object", "performWith", 2, perform);
    reg("Object", "performWith", 3, perform);
    reg("Object", "performWithArguments", 2, NATIVE {
        UNUSED;
        return vm.send(th, r, as_sym(a[0])->name, as_arr(a[1])->items);
    });
    reg("Nil", "initialize", 0, initialize);
    reg("Nil", "clone", 0, clone);
    reg("Nil", "sleep", 1, sleep);
    reg("Nil", "toString", 0, NATIVE {
        UNUSED;
        return vm.make_str("nil");
    });

    // --- Class ---------------------------------------------------------------------------------
    for (int argc = 0; argc <= 8; ++argc)
        reg("Class", "new", argc, NATIVE {
            UNUSED;
            return vm.instantiate(as_cls(r), a, &th);
        });
    reg("Class", "newWithArray", 1, NATIVE {
        UNUSED;
        return vm.instantiate(as_cls(r), as_arr(a[0])->items, &th);
    });
    reg("Class", "name", 0, NATIVE {
        UNUSED;
        return vm.make_str(as_cls(r)->name);
    });
    reg("Class", "findClass", 1, NATIVE {
        UNUSED;
        std::string name = a[0].tag == Tag::Sym ? as_sym(a[0])->name : as_str(a[0])->b;
        // Only a class that is loaded: the image's, or a scenario class already brought in (loadClass, loadEvent, a
        // constant). TextWindow asks for MahjongMain to pause a game on L1 and open its settings on triangle; on the PS2
        // the class is only there while the mahjong runs, so in an event scene the buttons do nothing. The scripts confirm
        // that findClass does not load: K2X_Script#findEvent calls it first and falls back to loadClass when it is nil. Finding it there called the class methods with no game and failed.
        if (!vm.classes.count(name) && !vm.image_classes.count(name)) return Value();
        ClassObj* c = vm.find_class(name);
        if (!c) return Value();  // nil when there is no such class
        Value v;
        v.tag = Tag::Class;
        v.p = vm.classes.at(name);
        return v;
    }, true);
    reg("Class", "initialize", 0, initialize);

    // --- Symbol --------------------------------------------------------------------------------
    reg("Symbol", "new", 1, NATIVE {
        UNUSED;
        return vm.symbol(as_str(a[0])->b);
    }, true);
    reg("Symbol", "getSymbolIfExist", 1, NATIVE {
        UNUSED;
        auto it = vm.symbols.find(as_str(a[0])->b);
        if (it == vm.symbols.end()) return Value();
        return vm.symbol(it->first);
    }, true);
    reg("Symbol", "toString", 0, NATIVE {
        UNUSED;
        return vm.make_str(as_sym(r)->name);
    });

    // --- String --------------------------------------------------------------------------------
    reg("String", "initialize", 0, initialize);
    reg("String", "initialize", 1, initialize);
    reg("String", "new", 0, NATIVE {
        UNUSED;
        return vm.make_str("");
    }, true);
    reg("String", "new", 1, NATIVE {
        UNUSED;
        // FIDELITY: read 0x8106C0AE: the argument is the room to reserve; the new string is empty.
        if (a[0].tag != Tag::Int) vm.raise("String:new argument was not Integer");
        return vm.make_str("");
    }, true);
    reg("String", "clone", 0, NATIVE {
        UNUSED;
        return vm.make_str(as_str(r)->b);
    });
    reg("String", "hashCode", 0, NATIVE {
        UNUSED;
        // The engine's (0x11D250): over the 16-bit characters, h = h + (h ^ c); keep 30 bits. HashMap
        // walks its table in hash order, so this decides the order of every table keyed by strings.
        uint32_t h = 0;
        for (int c : chars(as_str(r)->b)) h += h ^ uint32_t(c & 0xFFFF);
        return Value::integer(h & 0x3FFFFFFF);
    });
    reg("String", "length", 0, NATIVE {
        UNUSED;
        return Value::integer(int64_t(chars(as_str(r)->b).size()));
    });
    reg("String", "toString", 0, NATIVE {
        UNUSED;
        return r;
    });
    reg("String", "+", 1, NATIVE {
        UNUSED;
        return vm.make_str(as_str(r)->b + text_of(vm, th, a[0]));
    });
    reg("String", "=", 1, NATIVE {
        UNUSED;
        return Value::boolean(a[0].tag == Tag::Str && as_str(a[0])->b == as_str(r)->b);
    });
    reg("String", "<>", 1, NATIVE {
        UNUSED;
        return Value::boolean(!(a[0].tag == Tag::Str && as_str(a[0])->b == as_str(r)->b));
    });
    reg("String", "[]", 1, NATIVE {
        UNUSED;
        std::vector<int> codes = chars(as_str(r)->b);
        if (a[0].tag != Tag::Int || a[0].i < 0 || a[0].i >= int64_t(codes.size()))
            vm.raise("String index out of range", "ArrayIndexOutOfBoundsException");
        return Value::integer(codes[size_t(a[0].i)]);
    });
    reg("String", "atPut", 2, NATIVE {
        UNUSED;
        std::vector<int> codes = chars(as_str(r)->b);
        if (a[0].tag != Tag::Int || a[0].i < 0 || a[0].i >= int64_t(codes.size()))
            vm.raise("String index out of range", "ArrayIndexOutOfBoundsException");
        codes[size_t(a[0].i)] = int(a[1].i & 0xFFFF);
        as_str(r)->b = unchars(codes);
        return a[1];
    });
    reg("String", "append", 1, NATIVE {
        UNUSED;
        as_str(r)->b += text_of(vm, th, a[0]);
        return r;
    });
    reg("String", "setLength", 1, NATIVE {
        UNUSED;
        std::vector<int> codes = chars(as_str(r)->b);
        size_t n = size_t(a[0].i);
        codes.resize(n, 0x20);
        as_str(r)->b = unchars(codes);
        return r;
    });
    reg("String", "chararray", 0, NATIVE {
        UNUSED;
        std::vector<Value> items;
        for (int c : chars(as_str(r)->b)) items.push_back(Value::integer(c));
        return vm.make_arr(vm.find_class("UShortArray"), std::move(items));
    });
    reg("String", "toByteArray", 0, NATIVE {
        UNUSED;
        std::vector<Value> items;
        for (unsigned char c : as_str(r)->b) items.push_back(Value::integer(c));
        return vm.make_arr(vm.find_class("ByteArray"), std::move(items));
    });
    reg("String", "copyFromByteArray", 1, NATIVE {
        UNUSED;
        std::string s;
        for (auto& x : as_arr(a[0])->items) s.push_back(char(x.i));
        as_str(r)->b = s;
        return r;
    });
    reg("String", "newFromByteArray", 1, NATIVE {
        UNUSED;
        std::string s;
        for (auto& x : as_arr(a[0])->items) s.push_back(char(x.i));
        return vm.make_str(s);
    }, true);

    // --- Arrays --------------------------------------------------------------------------------
    for (auto [name, zero] : {std::pair<const char*, int>{"Array", -1}, {"ByteArray", 0}, {"UShortArray", 0}}) {
        int z = zero;
        reg(name, "new", 1, [z](VM& vm, Thread&, Value& r, std::vector<Value>& a) -> Value {
            if (a[0].tag != Tag::Int) vm.raise("Array:new argument is not Integer");
            Value fill = z < 0 ? Value() : Value::integer(z);
            return vm.make_arr(as_cls(r), std::vector<Value>(size_t(std::max<int64_t>(0, a[0].i)), fill));
        }, true);
        reg(name, "initialize", 0, initialize);
        reg(name, "initialize", 1, initialize);
        reg(name, "clone", 0, NATIVE {
            UNUSED;
            return vm.make_arr(as_arr(r)->cls, as_arr(r)->items);
        });
        reg(name, "[]", 1, NATIVE {
            UNUSED;
            auto& items = as_arr(r)->items;
            if (a[0].tag != Tag::Int || a[0].i < 0 || a[0].i >= int64_t(items.size()))
                vm.raise("array index out of range", "ArrayIndexOutOfBoundsException");
            return items[size_t(a[0].i)];
        });
        reg(name, "atPut", 2, NATIVE {
            UNUSED;
            auto& items = as_arr(r)->items;
            if (a[0].tag != Tag::Int || a[0].i < 0 || a[0].i >= int64_t(items.size()))
                vm.raise("array index out of range", "ArrayIndexOutOfBoundsException");
            items[size_t(a[0].i)] = a[1];
            return a[1];
        });
        reg(name, "length", 0, NATIVE {
            UNUSED;
            return Value::integer(int64_t(as_arr(r)->items.size()));
        });
        reg(name, "append", 2, NATIVE {
            UNUSED;
            auto& dst = as_arr(r)->items;
            std::vector<Value> src;
            if (a[1].tag == Tag::Arr) {
                src = as_arr(a[1])->items;
            } else {
                for (unsigned char c : as_str(a[1])->b) src.push_back(Value::integer(c));
            }
            // FIDELITY: read 0x8106761C (ByteArray): the receiver keeps its size, what does not fit is dropped, and a
            // position at or past its end raises. Array's own (0x8106706A) reads the source from the position's word
            // instead of the argument, a bug no script reaches; the port copies the argument there too.
            if (a[0].tag != Tag::Int || a[0].i < 0 || a[0].i >= int64_t(dst.size()))
                vm.raise("array index out of range", "ArrayIndexOutOfBoundsException");
            size_t pos = size_t(a[0].i);
            for (size_t i = 0; i < src.size() && pos + i < dst.size(); ++i) dst[pos + i] = src[i];
            return r;
        });
        reg(name, "equals", 1, NATIVE {
            UNUSED;
            if (a[0].tag != Tag::Arr) return Value::boolean(false);
            auto& x = as_arr(a[0])->items;
            auto& y = as_arr(r)->items;
            if (x.size() != y.size()) return Value::boolean(false);
            for (size_t i = 0; i < x.size(); ++i)
                if (!same(x[i], y[i])) return Value::boolean(false);  // FIDELITY: read 0x81066F8A: the words, so strings by identity
            return Value::boolean(true);
        });
        reg(name, "copyFrom", 1, NATIVE {
            UNUSED;
            auto& src = as_arr(a[0])->items;
            auto& dst = as_arr(r)->items;
            // Copies as many as the receiver holds. `Heroine.getList` builds `Array.new(count).copyFrom(vector.image())`
            // from a vector whose array has room for eight: the receiver must stay `count` long (confirmed: with
            // growth every list had eight nil entries and the scenes that judge by `getList(3).length()` failed).
            size_t n = std::min(dst.size(), src.size());
            for (size_t i = 0; i < n; ++i) dst[i] = src[i];
            return r;
        });
    }

    // --- Numbers -------------------------------------------------------------------------------
    for (const char* cname : {"Integer", "Float"}) {
        auto arith = [&](const char* op, int kind) {
            reg(cname, op, 1, [kind, cname](VM& vm, Thread&, Value& r, std::vector<Value>& a) -> Value {
                const Value& y = a[0];
                if (!is_number(y)) {
                    // `=` and `<>` answer false and true for anything that is not a number (nil, an object); only the
                    // other operators raise (Integer's natives at 0x11FEC0, 0x1201F8 and Float's at 0x120D00, read).
                    // RenaiMapParam#check compares a position with a nil one after a load.
                    if (kind == 9) return Value::boolean(false);
                    if (kind == 10) return Value::boolean(true);
                    vm.raise(std::string(cname) + ": right value was not Number");
                }
                bool ints = r.tag == Tag::Int && y.tag == Tag::Int;
                if (ints) {
                    int64_t x = r.i, z = y.i;
                    switch (kind) {
                        case 0: return Value::integer(x + z);
                        case 1: return Value::integer(x - z);
                        case 2: return Value::integer(x * z);
                        case 3: case 4: {
                            if (z == 0) throw std::runtime_error("ZeroDivisionError");
                            int64_t q = (x < 0 ? -x : x) / (z < 0 ? -z : z);
                            q = ((x >= 0) == (z >= 0)) ? q : -q;
                            return Value::integer(kind == 3 ? q : x - q * z);
                        }
                        case 5: return Value::boolean(x > z);
                        case 6: return Value::boolean(x < z);
                        case 7: return Value::boolean(x >= z);
                        case 8: return Value::boolean(x <= z);
                        case 9: return Value::boolean(x == z);
                        default: return Value::boolean(x != z);
                    }
                }
                double x = num(r), z = num(y);
                switch (kind) {
                    case 0: return Value::real(x + z);
                    case 1: return Value::real(x - z);
                    case 2: return Value::real(x * z);
                    case 3:
                        if (z == 0) throw std::runtime_error("ZeroDivisionError");
                        return Value::real(x / z);
                    case 4: return Value::real(std::fmod(x, z));
                    case 5: return Value::boolean(x > z);
                    case 6: return Value::boolean(x < z);
                    case 7: return Value::boolean(x >= z);
                    case 8: return Value::boolean(x <= z);
                    case 9: return Value::boolean(x == z);
                    default: return Value::boolean(x != z);
                }
            });
        };
        arith("+", 0); arith("-", 1); arith("*", 2); arith("/", 3); arith("%", 4); arith(">", 5); arith("<", 6);
        arith(">=", 7); arith("<=", 8); arith("=", 9); arith("<>", 10);
        reg(cname, "-U", 0, NATIVE {
            UNUSED;
            return r.tag == Tag::Int ? Value::integer(-r.i) : Value::real(-r.f);
        });
        reg(cname, "toString", 0, NATIVE {
            UNUSED;
            return vm.make_str(text_of(vm, th, r));
        });
        reg(cname, "toInteger", 0, NATIVE {
            UNUSED;
            return r.tag == Tag::Int ? r : Value::integer(int64_t(r.f));
        });
        reg(cname, "toFloat", 0, NATIVE {
            UNUSED;
            return Value::real(num(r));
        });
    }
    auto bitop = [&](const char* op, int kind) {
        reg("Integer", op, 1, [kind](VM& vm, Thread&, Value& r, std::vector<Value>& a) -> Value {
            if (a[0].tag != Tag::Int) vm.raise("Integer: right value was not Number");
            int64_t x = r.i, y = a[0].i;
            switch (kind) {
                case 0: return Value::integer(x & y);
                case 1: return Value::integer(x | y);
                case 2: return Value::integer(x ^ y);
                case 3: return Value::integer(y >= 0 && y < 63 ? (x << y) : 0);
                default: return Value::integer(y >= 0 && y < 63 ? (x >> y) : (x < 0 ? -1 : 0));
            }
        });
    };
    bitop("&", 0); bitop("|", 1); bitop("^", 2); bitop("shiftL", 3); bitop("shiftR", 4);
    reg("Integer", "~U", 0, NATIVE {
        UNUSED;
        return Value::integer(~r.i);
    });
    reg("Integer", "asChar", 0, NATIVE {
        UNUSED;
        return vm.make_str(unchars({int(r.i & 0xFFFF)}));
    });
    reg("Integer", "toByteArray", 0, NATIVE {
        UNUSED;
        int32_t v = int32_t(r.i);
        unsigned char b[4];
        std::memcpy(b, &v, 4);
        std::vector<Value> items;
        for (unsigned char c : b) items.push_back(Value::integer(c));
        return vm.make_arr(vm.find_class("ByteArray"), std::move(items));
    });
    // The inverses of `toByteArray`, used by `Serializer.parseInteger` / `parseFloat` when a save
    // is read back. Little-endian, like `toByteArray` (and like the PS2).
    auto first4 = [](VM& vm, const Value& r) {
        auto& items = as_arr(r)->items;
        if (items.size() < 4) vm.raise("ByteArray shorter than 4 bytes", "ArrayIndexOutOfBoundsException");
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= uint32_t(items[size_t(i)].i & 0xFF) << (8 * i);
        return v;
    };
    reg("ByteArray", "asInteger", 0, [first4](VM& vm, Thread&, Value& r, std::vector<Value>&) -> Value {
        return Value::integer(int32_t(first4(vm, r)));
    });
    reg("ByteArray", "asFloat", 0, [first4](VM& vm, Thread&, Value& r, std::vector<Value>&) -> Value {
        uint32_t u = first4(vm, r);
        float f;
        std::memcpy(&f, &u, 4);
        return Value::real(f);
    });
    reg("Float", "toByteArray", 0, NATIVE {
        UNUSED;
        float v = float(r.f);
        unsigned char b[4];
        std::memcpy(b, &v, 4);
        std::vector<Value> items;
        for (unsigned char c : b) items.push_back(Value::integer(c));
        return vm.make_arr(vm.find_class("ByteArray"), std::move(items));
    });
    reg("Float", "initialize", 1, initialize);
    reg("Integer", "initialize", 1, initialize);

    // FIDELITY: read 0x81068876: three 16-bit words (0x810F66EC, EE, F0), zero at the start and with no other direct reference,
    // so the engine's sequence is the same at every boot; the main menu draws one number a frame while it waits
    // (MainMenu.scfs), which is what makes games differ. The answer is the top half of n * state, in 32 bits.
    // AMG_SEED=n starts 1,009 * n draws later (tests: another mahjong deal).
    struct Rnd {
        uint16_t a = 0, b = 0, c = 0;
        uint32_t next() {
            const uint16_t a0 = a, b0 = b, c0 = c;
            a = uint16_t((((a0 ^ c0) & 2) ? 0x8000 : 0) | a0 >> 1);
            b = uint16_t(((c0 & 1) ? 0x8000 : 0) | b0 >> 1);
            const uint32_t t = uint32_t(a) + 0x47;
            c = uint16_t((((t >> 2) & 0x3FFF) ^ (((a0 & 1) ? 0x8000u : 0u) | c0 >> 1)) + b + ((t & 2) ? 1 : 0));
            return c;
        }
    };
    static Rnd rnd = [] {
        Rnd g;
        if (const char* e = std::getenv("AMG_SEED"))
            for (long long n = std::atoll(e) % 10000 * 1009; n > 0; --n) g.next();
        return g;
    }();
    reg("Number", "rnd", 1, NATIVE {
        UNUSED;
        const uint32_t n = a[0].tag == Tag::Int ? uint32_t(a[0].i) : 0;
        return Value::integer((n * rnd.next()) >> 16);
    }, true);

    // --- Booleans ------------------------------------------------------------------------------
    for (const char* cname : {"True", "False"}) {
        auto truth = [](const Value& v) { return v.tag == Tag::True; };
        (void)truth;
        // FIDELITY: read 0x8106F07C (the registration), 0x8106EFC2 (answers the receiver), 0x8106EFC6 (the argument): `&` and
        // `&&` answer the argument on True and the receiver on False, `|` and `||` the other way round, whatever the
        // argument's class. The English patch's TextWindow.waitOX computes `checkTap | buttons` and compares it with 0.
        reg(cname, "&&", 1, NATIVE {
            UNUSED;
            return r.tag == Tag::True ? a[0] : r;
        });
        reg(cname, "||", 1, NATIVE {
            UNUSED;
            return r.tag == Tag::True ? r : a[0];
        });
        reg(cname, "&", 1, NATIVE {
            UNUSED;
            return r.tag == Tag::True ? a[0] : r;
        });
        reg(cname, "|", 1, NATIVE {
            UNUSED;
            return r.tag == Tag::True ? r : a[0];
        });
        reg(cname, "^", 1, NATIVE {
            UNUSED;
            return Value::boolean((r.tag == Tag::True) != (a[0].tag == Tag::True));
        });
        reg(cname, "!U", 0, NATIVE {
            UNUSED;
            return Value::boolean(r.tag != Tag::True);
        });
        reg(cname, "ifTrue", 1, NATIVE {
            UNUSED;
            return r.tag == Tag::True ? a[0] : Value();
        });
        reg(cname, "ifFalse", 1, NATIVE {
            UNUSED;
            return r.tag == Tag::True ? Value() : a[0];
        });
        reg(cname, "ifTrueIfFalse", 2, NATIVE {
            UNUSED;
            return r.tag == Tag::True ? a[0] : a[1];
        });
        reg(cname, "ifFalseIfTrue", 2, NATIVE {
            UNUSED;
            return r.tag == Tag::True ? a[1] : a[0];
        });
        reg(cname, "toString", 0, NATIVE {
            UNUSED;
            return vm.make_str(r.tag == Tag::True ? "true" : "false");
        });
        reg(cname, "clone", 0, NATIVE {
            UNUSED;
            return r;
        });
    }

    // --- Math, System --------------------------------------------------------------------------
    auto math1 = [&](const char* name, double (*fn)(double)) {
        reg("Math", name, 1, [fn](VM&, Thread&, Value&, std::vector<Value>& a) -> Value {
            return Value::real(fn(num(a[0])));
        }, true);
    };
    math1("sin", std::sin); math1("cos", std::cos); math1("tan", std::tan); math1("asin", std::asin);
    math1("acos", std::acos); math1("atan", std::atan); math1("sqrt", std::sqrt);
    reg("Math", "abs", 1, NATIVE {
        UNUSED;
        // FIDELITY: read 0x8106F598: only an Integer is taken, and the answer is a Float.
        if (a[0].tag != Tag::Int) vm.raise("sqrt:arg is not Number");
        return Value::real(std::fabs(double(a[0].i)));
    }, true);

    auto print = NATIVE {
        UNUSED;
        vm.out.push_back(text_of(vm, th, a[0]));
        return Value();
    };
    // --- PortMessage: the card's message box (MemoryCard primitives 10 and 11) ------------------------------------------
    // fallback(kind): the line of the game's own message table (MemoryCard's, the same in every layer's order) for a
    // status whose printStatus* line is empty, which on the console the system dialog covered: a failed read of a
    // save that exists (status 2). 15 "loading failed" for LoadMenu, 11 "save failed" for the saves, 19 "system data
    // loading failed" at boot. "" when the table is not there.
    if (vm.sources.count("PortMessage")) {
        reg("PortMessage", "fallback", 1, NATIVE {
            UNUSED;
            ClassObj* cls = vm.find_class("MemoryCard");
            size_t line = a[0].tag == Tag::Int && a[0].i == 1 ? 15 : a[0].tag == Tag::Int && a[0].i == 2 ? 11 : 19;
            if (cls && cls->src)
                for (const auto& c : cls->src->constants)
                    if (c.tag == 8 && c.items.size() > line && c.items[0].tag == 5 && c.items[line].tag == 5)
                        return vm.make_str(c.items[line].s);
            return vm.make_str("");
        }, true);
    }
    // --- PortMouse: the native mouse's select thread (port/script/PortMouse.scfs, src/mouse_menus.hpp) ----------------
    if (vm.sources.count("PortMouse")) {
        reg("PortMouse", "mirror", 1, NATIVE {
            UNUSED;
            amg::mouse_menus_mirror(vm, a[0]);
            return Value();
        }, true);
        reg("PortMouse", "setLocal", 2, NATIVE {
            UNUSED;
            amg::mouse_menus_set_local(vm, a[0], a[1]);
            return Value();
        }, true);
    }
    // --- PortDebug: the developer menu's chooser (port/script/PortDebug.scfs) -------------------------------------------
    // speaker: the narrator, the nameless Character "SYS" (K2X_Script's class variable of that name, found by name).
    if (vm.sources.count("PortDebug")) {
        reg("PortDebug", "speaker", 0, NATIVE {
            UNUSED;
            ClassObj* k2x = vm.find_class("K2X_Script");
            if (k2x && k2x->src)
                for (const auto& [slot, name] : k2x->src->class_vars)
                    if (name == "SYS") return k2x->iv[size_t(slot)];
            return Value();
        }, true);
        // The scene picker (B-8d): sceneKeys(pattern, from, length) answers, sorted and without repeats, the part
        // [from, from + length) of every scene name that matches the pattern (eleven characters, `?` for any). A scene name
        // is a script of the shape n<chapter><code>_<kind><number><letter> (n0ski_ev01A, n2dea___19A): 2,421 in the
        // Vita's data, the event graph's nodes and the ones no route reaches.
        reg("PortDebug", "sceneKeys", 3, NATIVE {
            UNUSED;
            std::vector<Value> out;
            if (a[0].tag != Tag::Str || a[1].tag != Tag::Int || a[2].tag != Tag::Int) return vm.make_arr(vm.find_class("Array"), out);
            const std::string pattern = as_str(a[0])->b;
            std::set<std::string> keys;
            for (const auto& [name, src] : vm.sources) {
                (void)src;
                if (name.size() != 11 || name[0] != 'n' || !std::isdigit((unsigned char)name[1]) || name[5] != '_' ||
                    !std::isdigit((unsigned char)name[8]) || !std::isdigit((unsigned char)name[9]) ||
                    !std::isupper((unsigned char)name[10]))
                    continue;
                bool match = pattern.size() == 11;
                for (size_t i = 0; match && i < 11; ++i) match = pattern[i] == '?' || pattern[i] == name[i];
                if (match) keys.insert(name.substr(size_t(a[1].i), size_t(a[2].i)));
            }
            for (const auto& k : keys) out.push_back(vm.make_str(k));
            return vm.make_arr(vm.find_class("Array"), out);
        }, true);
        // labels(keys, last): the keys in the game's text (Latin letters full width, as the window draws them), then `last`.
        reg("PortDebug", "labels", 2, NATIVE {
            UNUSED;
            std::vector<Value> out;
            if (a[0].tag == Tag::Arr)
                for (const Value& k : as_arr(a[0])->items)
                    out.push_back(vm.make_str(k.tag == Tag::Str ? amg::port_settings::game_ascii(as_str(k)->b) : std::string()));
            out.push_back(a[1]);
            return vm.make_arr(vm.find_class("Array"), out);
        }, true);
    }
    // --- PortSettings: the port's rows in the game's Settings screen (port/script, src/port_settings.hpp) ---------------
    if (vm.sources.count("PortSettings")) {
        // armDebug: the main menu's developer entry was picked (PortHooks.mainSelect). The game then starts as for New
        // game, and the prologue's map (NodeMapMain.selectProlog, wrapped below) answers the developer menu instead.
        // armDebug(false) on any other entry, so that a New game after a cancelled name entry is a plain one. Here and not
        // under PortDebug: PortHooks calls it on every pick, and PortSettings is always loaded with PortHooks.
        reg("PortSettings", "armDebug", 1, NATIVE {
            UNUSED;
            vm.debug_menu_armed = a[0].tag == Tag::True;
            if (vm.debug_menu_armed) vm.debug_menu_used = true;
            return Value();
        }, true);
        // The rows must look like the game's own in whatever layer is loaded (the original Japanese, or the English
        // patch, which sets its own font size): read the size and the language from the game's ConfigSwitch, the class
        // that draws those rows, the first time a row is asked for.
        static auto layer = [](VM& vm) {
            static bool done = false;
            if (done) return;
            done = true;
            ClassObj* cls = vm.find_class("ConfigSwitch");
            if (!cls || !cls->src) return;
            bool japanese = false;
            int pitch = 18;
            for (const auto& c : cls->src->constants) {
                if (c.tag != 8 || c.items.empty()) continue;
                if (c.items[0].tag == 5) {  // the titles: kanji or kana (lead bytes 0x88 and up) mean the Japanese text
                    for (const auto& title : c.items)
                        for (size_t i = 0; i + 1 < title.s.size(); ++i) {
                            unsigned char lead = (unsigned char)title.s[i];
                            if (lead >= 0x88 && lead != 0xFF) japanese = true;
                            if (lead >= 0x81) ++i;
                        }
                } else if (c.items.size() == 5 && c.items[1].tag == 8 && !c.items[1].items.empty() && c.items[1].items[0].tag == 3) {
                    pitch = int(18.0f * c.items[1].items[0].f);  // the size scale of the game's row titles
                }
            }
            amg::port_settings::set_layer(japanese, pitch);
        };
        reg("PortSettings", "tabs", 0, NATIVE {
            UNUSED;
            return Value::integer(amg::port_settings::tabs());
        }, true);
        reg("PortSettings", "tabRows", 1, NATIVE {
            UNUSED;
            return Value::integer(amg::port_settings::tab_rows(int(a[0].i)));
        }, true);
        reg("PortSettings", "tabRow", 2, NATIVE {
            UNUSED;
            return Value::integer(amg::port_settings::tab_row(int(a[0].i), int(a[1].i)));
        }, true);
        reg("PortSettings", "tabTitle", 1, NATIVE {
            UNUSED;
            layer(vm);
            return vm.make_str(amg::port_settings::tab_title(int(a[0].i)));
        }, true);
        reg("PortSettings", "menuLabel", 0, NATIVE {
            UNUSED;
            layer(vm);
            return vm.make_str(amg::port_settings::menu_label());
        }, true);
        // The developer menu's entry of the main menu (B-8b): shown when the "devmenu" row is on (or AMG_DEVMENU is set).
        reg("PortSettings", "devMenu", 0, NATIVE {
            UNUSED;
            return Value::boolean(std::getenv("AMG_DEVMENU") || amg::port_settings::is_on("devmenu"));
        }, true);
        reg("PortSettings", "devLabel", 0, NATIVE {
            UNUSED;
            layer(vm);
            return vm.make_str(amg::port_settings::dev_label());
        }, true);
        reg("PortSettings", "reset", 1, NATIVE {
            UNUSED;
            amg::port_settings::reset(int(a[0].i));
            return Value();
        }, true);
        // A game object's instance variable by its name (field / setField): the port's classes reach into the game's
        // (CommandMenu's icons, ConfigDialog's pages) without depending on the slot numbers of one release or layer.
        static auto slot_of = [](const Value& obj, const Value& name) -> Value* {
            if (obj.tag != Tag::Obj || (name.tag != Tag::Str && name.tag != Tag::Sym)) return nullptr;
            auto* o = static_cast<ObjObj*>(obj.p.get());
            const std::string& wanted = name.tag == Tag::Str ? static_cast<StrObj*>(name.p.get())->b
                                                             : static_cast<SymObj*>(name.p.get())->name;
            for (ClassObj* c = o->cls; c; c = c->parent)
                if (c->src)
                    for (const auto& [slot, n] : c->src->instance_vars)
                        if (n == wanted && slot >= 0 && size_t(slot) < o->iv.size()) return &o->iv[size_t(slot)];
            return nullptr;
        };
        reg("PortSettings", "field", 2, NATIVE {
            UNUSED;
            Value* v = slot_of(a[0], a[1]);
            return v ? *v : Value();
        }, true);
        reg("PortSettings", "setField", 3, NATIVE {
            UNUSED;
            if (Value* v = slot_of(a[0], a[1])) *v = a[2];
            return Value();
        }, true);
        reg("PortSettings", "pitch", 0, NATIVE {
            UNUSED;
            layer(vm);
            return Value::integer(amg::port_settings::pitch());
        }, true);
        reg("PortSettings", "debugText", 1, NATIVE {
            UNUSED;
            layer(vm);
            static const char* en[] = {"< Prev", "Next >", "Back"};
            static const char* ja[] = {"←前へ", "次へ→", "戻る"};
            int i = a[0].tag == Tag::Int && a[0].i >= 0 && a[0].i < 3 ? int(a[0].i) : 0;
            return vm.make_str(amg::port_settings::game_label(en[i], ja[i]));
        }, true);
        reg("PortSettings", "label", 1, NATIVE {
            UNUSED;
            layer(vm);
            return vm.make_str(amg::port_settings::label(int(a[0].i)));
        }, true);
        reg("PortSettings", "text", 1, NATIVE {
            UNUSED;
            layer(vm);
            return vm.make_str(amg::port_settings::text(int(a[0].i)));
        }, true);
        reg("PortSettings", "step", 2, NATIVE {
            UNUSED;
            amg::port_settings::step(int(a[0].i), int(a[1].i));
            return Value();
        }, true);
    }
    reg("System", "print", 1, print, true);
    reg("System", "println", 1, print, true);
    for (const char* n : {"getLine", "gc", "FullGC", "gcfr"})
        reg("System", n, 0, NATIVE {
            UNUSED;
            return Value();
        }, true);
    reg("System", "initialize", 0, initialize);

    // --- Thread --------------------------------------------------------------------------------
    reg("Thread", "currentThread", 0, NATIVE {
        UNUSED;
        if (th.object.tag == Tag::Nil) {
            th.object = vm.make_obj(vm.find_class("Thread"));
            as_obj(th.object)->thread = &th;
        }
        return th.object;
    }, true);
    // killall (0x11F540, read): every script thread but the caller ends. K2X_Script.reset (a load, back to the title)
    // calls it before setup builds the actors, stages and windows again; doing nothing here left the old ones
    // running, thirty more actor threads at each reset, and long sessions slowed down (case C2).
    reg("Thread", "killall", 0, NATIVE {
        UNUSED;
        for (Thread* t : vm.live_threads)
            if (t != &th) t->done = true;
        return Value();
    }, true);
    reg("Thread", "initialize", 0, initialize);
    reg("Thread", "start", 1, NATIVE {
        UNUSED;
        Thread* t = vm.new_thread(a[0], "run", {}, "thread");
        t->object = r;
        as_obj(r)->thread = t;
        t->parent = &th;
        t->wake_tick = vm.tick;
        t->start();
        return r;
    });
    reg("Thread", "kill", 0, NATIVE {
        UNUSED;
        if (as_obj(r)->thread) as_obj(r)->thread->done = true;
        return r;
    });
    reg("Thread", "parent", 0, NATIVE {
        UNUSED;
        Thread* t = as_obj(r)->thread;
        return t && t->parent ? t->parent->object : Value();
    });
    reg("Thread", "detach", 0, NATIVE {
        UNUSED;
        return r;
    });
    reg("Thread", "isHalt", 0, NATIVE {
        UNUSED;
        Thread* t = as_obj(r)->thread;
        return Value::boolean(!t || t->done);  // FIDELITY: read 0x8106D556: no machine left, or its flags are 0
    });

    // Debug aid (AMG_SKIP_PROLOGUE, or --skip-prologue in the window): the prologue scene runs in the
    // game's own skip mode (GameParam.isSkip answers true while it runs), so it goes by quickly but
    // still does everything it does in play, such as opening the heroines' nodes for day 1.
    if (std::getenv("AMG_SKIP_PROLOGUE")) {
        static bool forcing = false;
        ClassObj* k2x = vm.find_class("K2X_Script");
        ClassObj* param = vm.find_class("GameParam");
        if (k2x && param) {
            auto chain = k2x->imethods.find(VM::key(vm.intern("execEventChain"), 1));
            auto skip = param->cmethods.find(VM::key(vm.intern("isSkip"), 0));
            if (chain != k2x->imethods.end() && chain->second.method && skip != param->cmethods.end() &&
                skip->second.method) {
                std::shared_ptr<Method> original_chain = chain->second.method, original_skip = skip->second.method;
                Callable wrap_chain;
                wrap_chain.native = [original_chain](VM&, Thread& th, Value& r, std::vector<Value>& a) -> Value {
                    bool prologue = !a.empty() && a[0].tag == Tag::Str && as_str(a[0])->b == "n0dea_ev01A";
                    if (prologue) forcing = true;
                    Value result = th.invoke(r, original_chain, a);
                    if (prologue) forcing = false;
                    return result;
                };
                chain->second = wrap_chain;
                Callable wrap_skip;
                wrap_skip.native = [original_skip](VM&, Thread& th, Value& r, std::vector<Value>& a) -> Value {
                    return forcing ? Value::boolean(true) : th.invoke(r, original_skip, a);
                };
                skip->second = wrap_skip;
            }
        }
    }

    // Scene harness (AMG_SCENE=<event name>): the first event the game starts after the title is
    // replaced by that scene, which runs in the game's skip mode (GameParam.isSkip true), and the
    // machine stops when it returns. Used by `amagami_vm --scene`.
    if (const char* scene = std::getenv("AMG_SCENE")) {
        static bool force_skip = false;
        vm.scene_name = scene;
        // Fast boot: the title screens, the menu and the prologue's map answer at once (AMG_SCENE_BOOT=full
        // keeps the real ones). Nothing the scene needs comes from them: the first event is reached the
        // same way, with the defaults the game's own start sets up.
        if (!std::getenv("AMG_SCENE_BOOT")) {
            auto answer = [&vm](const char* cls, bool class_side, const char* name, int argc, Value result) {
                ClassObj* c = vm.find_class(cls);
                if (!c) return;
                auto& table = class_side ? c->cmethods : c->imethods;
                auto it = table.find(VM::key(vm.intern(name), argc));
                if (it == table.end()) return;
                Callable fixed;
                fixed.native = [result](VM&, Thread&, Value&, std::vector<Value>&) -> Value { return result; };
                it->second = fixed;
            };
            answer("TitleLogo", false, "scriptMain", 1, Value());
            answer("MainMenu", false, "scriptMain", 0, Value::boolean(true));
            answer("NodeMapMain", false, "selectProlog", 0, vm.make_str("n0dea_ev01A"));
        }
        ClassObj* k2x = vm.find_class("K2X_Script");
        ClassObj* param = vm.find_class("GameParam");
        if (k2x && param) {
            auto exec = k2x->imethods.find(VM::key(vm.intern("execEvent"), 1));
            auto skip = param->cmethods.find(VM::key(vm.intern("isSkip"), 0));
            if (exec != k2x->imethods.end() && exec->second.method && skip != param->cmethods.end() &&
                skip->second.method) {
                std::shared_ptr<Method> original_exec = exec->second.method, original_skip = skip->second.method;
                // AMG_SCENE_STATE=fan: a game in progress instead of a new one. The mid-chapter scenes choose among
                // the heroines by their level (getList(3) likes, getList(4) friends), which is empty in a new
                // game. Heroine 1 likes the player (level 2, star 2), 2 and 3 are friends (level 2, star 1), the
                // others are acquaintances (level 1); heroines 1 and 2 are the Christmas candidates. `level` and `star` are
                // found by name (instance variables 29 and 32 on the PS2, 30 and 33 in the Vita's system image).
                auto preset_state = [](VM& v, Thread& th) {
                    ClassObj* hero = v.find_class("Heroine");
                    if (!hero) return;
                    auto get = hero->cmethods.find(VM::key(v.intern("getObj"), 1));
                    if (get == hero->cmethods.end() || !get->second.method) return;
                    int level_slot = -1, star_slot = -1;
                    if (hero->src)
                        for (const auto& [slot, name] : hero->src->instance_vars) {
                            if (name == "level") level_slot = slot;
                            if (name == "star") star_slot = slot;
                        }
                    if (level_slot < 0 || star_slot < 0) return;
                    Value cls;
                    cls.tag = Tag::Class;
                    cls.p = v.classes.at("Heroine");
                    for (int n = 1; n <= 8; ++n) {
                        Value h = th.invoke(cls, get->second.method, {Value::integer(n - 1)});
                        if (h.tag != Tag::Obj) continue;
                        auto* o = static_cast<ObjObj*>(h.p.get());
                        int level = n == 1 ? 2 : n <= 3 ? 2 : 1, star = n == 1 ? 2 : n <= 3 ? 1 : 0;
                        o->iv[size_t(level_slot)] = Value::integer(level);
                        o->iv[size_t(star_slot)] = Value::integer(star);
                        // Heroines 1 and 2 are the two Christmas candidates (`Heroine.getXmas`), which the
                        // December scenes (`skx_me03*`) read as a pair.
                        if (n <= 2) v.send(th, h, "setXmas", {});
                    }
                };
                const bool state_fan = std::getenv("AMG_SCENE_STATE") && std::string(std::getenv("AMG_SCENE_STATE")) == "fan";
                Callable wrap_exec;
                wrap_exec.native = [original_exec, preset_state, state_fan](VM& v, Thread& th, Value& r, std::vector<Value>& a) -> Value {
                    if (state_fan && !v.scene_started) preset_state(v, th);
#ifndef _WIN32
                    // --fork: the game booted once and stands at its first event. Each scene of the list runs in a
                    // copy of this process (fork), so it starts from exactly this state, as if alone, and the boot
                    // (most of a small scene's instructions) is not repeated. The parent only waits; a child that
                    // runs out of wall-clock time is killed by its alarm and reported here.
                    if (v.fork_scenes && !v.scene_started && !v.fork_child) {
                        std::vector<std::string> queue = v.scene_queue;
                        if (queue.empty()) queue.push_back(v.scene_name);
                        for (const std::string& name : queue) {
                            std::fflush(stdout);
                            std::fflush(stderr);
                            pid_t pid = fork();
                            if (pid == 0) {
                                v.fork_child = true;
                                v.scene_queue = {name};
                                v.scene_name = name;
                                if (v.fork_timeout > 0) alarm(unsigned(v.fork_timeout));
                                break;
                            }
                            int status = 0;
                            waitpid(pid, &status, 0);
                            if (WIFSIGNALED(status)) {
                                int sig = WTERMSIG(status);
                                std::printf("SCENE %s %s ticks=0 steps=0 signal %d\n", name.c_str(),
                                            sig == SIGALRM ? "TIMEOUT" : "CRASH", sig);
                                std::fflush(stdout);
                            }
                        }
                        if (!v.fork_child) {
                            std::fflush(stdout);
                            std::_Exit(0);
                        }
                    }
#endif
                    if (v.scene_chain) {
                        // The first event is the scene asked for; the ones it chains to follow as in the game.
                        bool first = !v.scene_started;
                        v.scene_started = true;
                        if (first) {
                            force_skip = true;
                            if (!a.empty()) a[0] = v.make_str(v.scene_name);
                        }
                        if (!a.empty() && a[0].tag == Tag::Str) v.chain_names.push_back(as_str(a[0])->b);
                        // The name was swapped here, after any outer wrapper of execEvent looked at the original one,
                        // so a scene without an EventNode (the developer menu n0sox_ev19A) is run directly here.
                        if (first && !a.empty() && a[0].tag == Tag::Str && v.find_class("EventNode")) {
                            Value cls;
                            cls.tag = Tag::Class;
                            cls.p = v.classes.at("EventNode");
                            if (v.send(th, cls, "getNode", {a[0]}).tag == Tag::Nil) {
                                Value found = v.send(th, r, "findEvent", {a[0]});
                                if (found.tag == Tag::Nil) v.raise("no event class named " + v.scene_name);
                                Value object = v.send(th, found, "new", {});
                                Value block = Value::integer(0), result;
                                for (;;) {
                                    result = v.send(th, object, "scriptMain", {block});
                                    if (result.tag != Tag::Int) break;
                                    block = result;
                                }
                                return result;
                            }
                        }
                        return th.invoke(r, original_exec, a);
                    }
                    if (v.scene_started) return th.invoke(r, original_exec, a);
                    v.scene_started = true;
                    force_skip = true;
                    Value result;
                    if (v.scene_queue.empty()) v.scene_queue.push_back(v.scene_name);
                    // One scene or a list of them: after each one that ends normally the next starts in the
                    // same machine. A scene that fails or hangs ends the process (main prints its line) and
                    // the driver starts a new one with the rest.
                    for (size_t i = 0; i < v.scene_queue.size(); ++i) {
                        v.scene_name = v.scene_queue[i];
                        int64_t steps_before = v.steps, tick_before = v.tick;
                        if (v.scene_budget > 0) {
                            // The staff roll of an ending lasts about 100 million instructions (98 M measured).
                            const std::string& n = v.scene_name;
                            // n0skx_ep00A (the prologue's long last scene) needs about 110 million.
                            bool ending = (n.size() > 8 && n[5] == '_' && n[6] == 'x' && (n[7] == 'd' || n[7] == 'p' || n[7] == 's')) ||
                                          n == "n0skx_ep00A";
                            v.max_steps = v.steps + (ending ? std::max<int64_t>(v.scene_budget, 150'000'000) : v.scene_budget);
                        }
                        v.stub_hits.clear();
                        std::vector<Value> args = {v.make_str(v.scene_name)};
                        // A script that is not a node of the event graph (a scene another one chains to,
                        // a cut-in) has no read record, and execEvent would fail on it. It is run the way
                        // execEvent runs one: build the class, then scriptMain(block) until it answers
                        // something that is not an integer.
                        Value event_node;
                        if (ClassObj* en = v.find_class("EventNode")) {
                            event_node.tag = Tag::Class;
                            event_node.p = v.classes.at("EventNode");
                            (void)en;
                        }
                        bool is_node = false;
                        if (event_node.tag == Tag::Class) {
                            Value node = v.send(th, event_node, "getNode", args);
                            is_node = node.tag != Tag::Nil;
                        }
                        if (is_node) {
                            result = th.invoke(r, original_exec, args);
                        } else {
                            if (std::getenv("AMG_LOADER_DEBUG"))
                                std::fprintf(stderr, "direct run of %s: source %zu, class %p%c", v.scene_name.c_str(),
                                             v.sources.count(v.scene_name), (void*)v.find_class(v.scene_name), 10);
                            Value found = v.send(th, r, "findEvent", args);
                            if (found.tag == Tag::Nil) {
                                v.raise("no event class named " + v.scene_name);
                            }
                            Value object = v.send(th, found, "new", {});
                            Value block = Value::integer(0);
                            for (;;) {
                                result = v.send(th, object, "scriptMain", {block});
                                if (result.tag != Tag::Int) break;
                                block = result;
                            }
                        }
                        if (v.scene_queue.size() > 1) {
                            std::string stubs;
                            for (const auto& h : v.stub_hits) stubs += (stubs.empty() ? "" : ",") + h;
                            std::printf("SCENE %s DONE ticks=%lld steps=%lld\n", v.scene_name.c_str(),
                                        (long long)(v.tick - tick_before), (long long)(v.steps - steps_before));
                            std::printf("SCENEINFO %s at=- stubs=%s\n", v.scene_name.c_str(),
                                        stubs.empty() ? "-" : stubs.c_str());
                            std::fflush(stdout);
                        }
                    }
                    force_skip = false;
                    v.scene_done = true;
                    v.max_steps = 0;  // every script thread ends at its next instruction
                    return result;
                };
                exec->second = wrap_exec;
                // With --chain the run ends when the chain does (execEventChain returns).
                auto chain_it = k2x->imethods.find(VM::key(vm.intern("execEventChain"), 1));
                if (std::getenv("AMG_SCENE_CHAIN") && chain_it != k2x->imethods.end() && chain_it->second.method) {
                    vm.scene_chain = true;
                    std::shared_ptr<Method> original_chain = chain_it->second.method;
                    Callable wrap_chain;
                    wrap_chain.native = [original_chain](VM& v, Thread& th, Value& r, std::vector<Value>& a) -> Value {
                        Value result = th.invoke(r, original_chain, a);
                        if (v.scene_started) {
                            force_skip = false;
                            v.scene_done = true;
                            v.max_steps = 0;
                        }
                        return result;
                    };
                    chain_it->second = wrap_chain;
                }
                Callable wrap_skip;
                // AMG_SCENE_NOSKIP: the scene runs at the game's own pace (reference screens against PCSX2).
                static const bool no_skip = std::getenv("AMG_SCENE_NOSKIP") != nullptr;
                wrap_skip.native = [original_skip](VM&, Thread& th, Value& r, std::vector<Value>& a) -> Value {
                    return force_skip && !no_skip ? Value::boolean(true) : th.invoke(r, original_skip, a);
                };
                skip->second = wrap_skip;
            }
        }
    }

    // Developer scenes (B-8): a script outside the event graph, such as the debug menu n0sox_ev19A or a scene it names,
    // has no EventNode, and the game's execEvent stops on the nil one (`isRead` of nil). With AMG_DEBUG_MENU set, such a
    // name is run the way execEvent runs one, without the read marks and the pass record (there is no node to keep
    // them): build the class, call scriptMain(block) until it answers something that is not an integer. A name that
    // is a node goes through the game's own execEvent. Off until the menu is used (or AMG_DEBUG_MENU is set), so that
    // other runs do exactly what they did before.
    // The main menu's developer entry (PortDebug.arm) makes the prologue's map answer the menu's name once: the game
    // has started as for New game, and GameMain.prolog hands that name to execEventChain.
    if (ClassObj* map = vm.find_class("NodeMapMain")) {
        auto it = map->imethods.find(VM::key(vm.intern("selectProlog"), 0));
        if (it != map->imethods.end()) {
            Callable previous = it->second;
            Callable wrapped;
            wrapped.native = [previous](VM& v, Thread& th, Value& r, std::vector<Value>& a) -> Value {
                if (v.debug_menu_armed) {
                    v.debug_menu_armed = false;
                    return v.make_str("n0sox_ev19A");
                }
                return previous.method ? th.invoke(r, previous.method, a) : v.call(r, previous, a, &th);
            };
            it->second = wrapped;
        }
    }
    // B-8c: GameParam.isDebug, the game's own debug flag (a class variable the game sets false and never true), answers
    // true when the port's "Game debug flag" row is on (or AMG_GAME_DEBUG is set). Only the mahjong reads it: MahjongMain
    // then loads its debug classes (MahjongDebug, Yama_Debug, Player_Debug, Taku_Debug) and opens MahjongDebug's menu on
    // the button of mask 1024, which the port gives to F5 and the right stick's click while the flag is on (input.cpp).
    if (ClassObj* param = vm.find_class("GameParam")) {
        auto it = param->cmethods.find(VM::key(vm.intern("isDebug"), 0));
        if (it != param->cmethods.end()) {
            Callable previous = it->second;
            Callable wrapped;
            wrapped.native = [previous](VM& v, Thread& th, Value& r, std::vector<Value>& a) -> Value {
                if (amg::port_settings::game_debug()) return Value::boolean(true);
                return previous.method ? th.invoke(r, previous.method, a) : v.call(r, previous, a, &th);
            };
            it->second = wrapped;
        }
    }
    // The menu started from the main menu comes back after each chain it starts, as a tool would; its "exit" entry goes
    // back to the title the way the game menu's "return to title" does (RestartException with no state, which
    // GameMain.scriptMain catches). Only for the chain that the prologue's map answered with the menu.
    if (ClassObj* k2x = vm.find_class("K2X_Script")) {
        auto it = k2x->imethods.find(VM::key(vm.intern("execEventChain"), 1));
        if (it != k2x->imethods.end()) {
            Callable previous = it->second;
            Callable wrapped;
            wrapped.native = [previous](VM& v, Thread& th, Value& r, std::vector<Value>& a) -> Value {
                auto run = [&]() { return previous.method ? th.invoke(r, previous.method, a) : v.call(r, previous, a, &th); };
                const bool menu = v.debug_menu_used && !a.empty() && a[0].tag == Tag::Str && as_str(a[0])->b == "n0sox_ev19A";
                if (!menu) return run();
                for (;;) {
                    v.debug_menu_exit = false;
                    v.debug_pick.clear();
                    a[0] = v.make_str("n0sox_ev19A");
                    run();
                    if (v.debug_menu_exit) break;
                    // A scene from the picker (B-8d) runs as a chain of its own, inside PortDebug.runScene's try: a scene
                    // that fails comes back here (and so to the menu); "return to title" still goes through.
                    if (!v.debug_pick.empty() && v.find_class("PortDebug")) {
                        Value cls;
                        cls.tag = Tag::Class;
                        cls.p = v.classes.at("PortDebug");
                        std::vector<Value> args = {r, v.make_str(v.debug_pick)};
                        v.debug_pick.clear();
                        v.send(th, cls, "runScene", args);
                    }
                }
                Value restart;
                if (v.find_class("RestartException")) {
                    Value cls;
                    cls.tag = Tag::Class;
                    cls.p = v.classes.at("RestartException");
                    restart = v.send(th, cls, "new", {});
                }
                throw ScriptThrow{restart, {}};
            };
            it->second = wrapped;
        }
    }
    {
        static const bool forced = std::getenv("AMG_DEBUG_MENU") != nullptr;
        ClassObj* k2x = vm.find_class("K2X_Script");
        if (k2x) {
            auto it = k2x->imethods.find(VM::key(vm.intern("execEvent"), 1));
            if (it != k2x->imethods.end()) {
                Callable previous = it->second;
                Callable wrapped;
                wrapped.native = [previous](VM& v, Thread& th, Value& r, std::vector<Value>& a) -> Value {
                    ClassObj* en = v.find_class("EventNode");
                    if ((forced || v.debug_menu_used) && en && !a.empty() && a[0].tag == Tag::Str) {
                        Value cls;
                        cls.tag = Tag::Class;
                        cls.p = v.classes.at("EventNode");
                        Value node = v.send(th, cls, "getNode", {a[0]});
                        if (node.tag == Tag::Nil) {
                            Value found = v.send(th, r, "findEvent", {a[0]});
                            if (found.tag == Tag::Nil) return Value();
                            Value object = v.send(th, found, "new", {});
                            Value block = Value::integer(0), result;
                            for (;;) {
                                result = v.send(th, object, "scriptMain", {block});
                                if (result.tag != Tag::Int) break;
                                block = result;
                            }
                            return result;
                        }
                    }
                    return previous.method ? th.invoke(r, previous.method, a) : v.call(r, previous, a, &th);
                };
                it->second = wrapped;
            }
        }
    }

    // --- Engine primitives: headless stubs -----------------------------------------------------
    static const std::pair<const char*, int> counts[] = {
        {"ActorPicture", 26}, {"BG_Picture", 17}, {"Balloon", 2}, {"ClockIcon", 4}, {"ControlPad", 7},
        {"CutInWindow", 2}, {"EventPicture", 4}, {"ExtraPicture", 15}, {"FontChar", 11}, {"FontChar2", 2},
        {"FontCharEx", 1}, {"K2X_Script", 5}, {"LightBall", 2}, {"MemoryCard", 11}, {"Music", 6},
        {"NodeMapIcon", 8}, {"NodeMapNaviBase", 3}, {"SnowEffect", 9}, {"Sound", 6}, {"Sprite", 19},
        {"StandExt", 1}, {"StructPicture", 2}, {"Voice", 11}};
    // A primitive that does not touch slot 0 returns `self`, which lets script wrappers chain
    // (`sprite.setPos(...).setAlpha(...)`). Some only update state that the script reads back.
    PrimFn stub = [](VM&, Thread&, std::vector<Value>& st, size_t b, Method&) -> Value { return st[b]; };
    for (auto& [name, count] : counts) {
        ClassObj* c = vm.find_class(name);
        if (!c) continue;
        for (int n = 0; n < count; ++n) {
            // The same stub, but it leaves a trace: which stubbed primitives a run reaches is what
            // `amagami_vm --scene` reports, and what decides which to implement first.
            std::string label = std::string(name) + "." + std::to_string(n);
            c->prims[n] = [label](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) -> Value {
                v.stub_hits.insert(label);
                return st[b];
            };
            vm.stub_type = &c->prims[n].target_type();
        }
    }
    auto prim = [&](const char* cls, int n, PrimFn fn) {
        ClassObj* c = vm.find_class(cls);
        if (c) c->prims[n] = std::move(fn);
    };
    // Scripted input and a formatted memory card.
    // Every caller gets SceCtrl's layout. FIDELITY: read 0x81001CE8 / 0x81001AEC (d1-menus-and-pad.md 1.1): the engine
    // hands every script the same SceCtrl word, with no caller test; the Vita's scenario scripts were rebuilt for it
    // (Taku's cursor tests `& 128` and `& 32`, where the PS2's tests `& 32768`). Until 2026-11-30 the port gave the
    // scenario classes the PS2 mask, a rule drawn from reading the PS2's scripts (F4-52, now closed).
    prim("ControlPad", 0, [](VM& v, Thread&, std::vector<Value>&, size_t, Method&) {
        return Value::integer(v.buttons_held());
    });
    prim("ControlPad", 1, [](VM& v, Thread&, std::vector<Value>&, size_t, Method&) {
        return Value::integer(v.buttons_pressed());
    });
    prim("ControlPad", 4, [](VM&, Thread&, std::vector<Value>&, size_t, Method&) { return Value::integer(0); });
    // 2 rapid: the newly pressed buttons plus the engine's auto-repeat (VM::buttons_rapid).
    prim("ControlPad", 2, [](VM& v, Thread&, std::vector<Value>&, size_t, Method&) {
        return Value::integer(v.buttons_rapid());
    });
    // 5 analog(n) (Vita 0x81001D50): axis n for 0 to 3, as a signed value centred on 0; on Vita
    // 4 and 5 are the left and right stick's length, int(sqrt(x*x + y*y)) (the map reads analog(4)), anything else
    // 0. It used to answer 128, a stick pushed fully over, which scrolled the album's tall pictures on their own
    // (A0_album#UpDown).
    prim("ControlPad", 5, [](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
        int64_t n = st[b + 1].tag == Tag::Int ? st[b + 1].i : 0;
        auto axis = [&](int64_t k) { return v.tick < v.analog_from ? 0 : v.analog[k]; };
        if (n >= 0 && n < 4) return Value::integer(axis(n));
        if (n == 4 || n == 5) {
            double x = axis((n - 4) * 2), y = axis((n - 4) * 2 + 1);
            return Value::integer(int64_t(float(std::sqrt(float(x * x + y * y)))));
        }
        return Value::integer(0);
    });
    // 6 actPausePrim(level, on): vibration (ControlPad.scfs, two arguments). 3 resetRapid (no arguments): restarts the
    // auto-repeat count (Vita 0x8107CB44 clears it). 4 is the pressure, always 0.
    prim("ControlPad", 6, [](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
        if (v.on_rumble && st.size() > b + 2) v.on_rumble(double(st[b + 1].i) / 255.0, st[b + 2].i != 0);
        return st[b];
    });
    prim("ControlPad", 3, [](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
        v.rapid_count = 0;
        return st[b];
    });
    // The image declares `ByteArray : Object`, but the save scripts need it to be an
    // ArrayedCollection: `StringInputStream#initialize` rejects anything else (so every
    // `Serializer.restore` of a card buffer would throw) and `Serializer.serialize` stores a nested
    // ByteArray (the `morning` blob) through that test. The PS2 engine must link it there itself.
    if (ClassObj* ba = vm.find_class("ByteArray"); ba && ba->parent == vm.find_class("Object"))
        if (ClassObj* ac = vm.find_class("ArrayedCollection")) ba->parent = ac;
    // The memory card is a folder of files (docs/technical/save.md). Arguments start at st[b + 1].
    // 0 isChanged: the "card" never changes under the game.
    // Voice.length(n) without a sound engine: no voice, so no text pacing to follow (frames).
    prim("Voice", 5, [](VM&, Thread&, std::vector<Value>&, size_t, Method&) { return Value::integer(0); });
    prim("MemoryCard", 0, [](VM&, Thread&, std::vector<Value>&, size_t, Method&) { return Value::boolean(false); });
    // 1 status: 2 (ready, ebKore+ save present) once the system data exists, else 6 (usable, no save yet).
    prim("MemoryCard", 1, [](VM& v, Thread&, std::vector<Value>&, size_t, Method&) {
        // AMG_CARD_STATUS=N forces the answer (tests of the Vita's card error paths, tests/cases/Y5, Y6: 7 broken,
        // 3 or 5 no room, 1 no card); the real card never reports them here.
        if (const char* forced = std::getenv("AMG_CARD_STATUS")) return Value::integer(std::atoi(forced));
        std::error_code ec;
        bool any = std::filesystem::exists(save_dir(v) / "vita_system.bin", ec);
        return Value::integer(any ? 2 : 6);
    });
    // PS Vita system image (D-020): MemoryCard has its own primitive numbers and signatures (read from its
    // methods and their callers, docs/technical/vita-cpk-format.md). The trailing flag some take is ignored, as the
    // engine does: FIDELITY: read 0x81005C20 (prims 2 to 6 store it as a byte at 0x810CA8B8; no code reads that byte,
    // directly or through a base register, d1-misc.md 4.3). The files are the save folder's vita_* ones.
    {
        auto vita_file = [](const VM& v, const std::string& name) { return save_dir(v) / ("vita_" + name); };
        auto read_system = [vita_file](const VM& v, std::string& payload) {
            return read_save(vita_file(v, "system.bin"), KIND_SYSTEM, payload);
        };
        // 2 checkData(flag): the script then asks the card itself (checkData().isOK()).
        prim("MemoryCard", 2, [](VM&, Thread&, std::vector<Value>& st, size_t b, Method&) { return st[b]; });
        // 3 createFileSystemPrim(system, flag) and 4 writeSystemData(buf, flag): the system data.
        PrimFn write_system = [vita_file](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
            if (!is_byte_array(v, st[b + 1])) return Value::integer(SAVE_ERR_ARG);
            std::error_code ec;
            std::filesystem::create_directories(save_dir(v), ec);
            bool ok = write_save(vita_file(v, "system.bin"), KIND_SYSTEM, bytes_of(st[b + 1]));
            return Value::integer(ok ? 0 : SAVE_ERR_IO);
        };
        prim("MemoryCard", 3, write_system);
        prim("MemoryCard", 4, write_system);
        // 5 readSystemData(buf, flag)
        prim("MemoryCard", 5, [read_system](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
            if (!is_byte_array(v, st[b + 1])) return Value::integer(SAVE_ERR_ARG);
            std::string payload;
            int rc = read_system(v, payload);
            return Value::integer(rc ? rc : fill_buffer(st[b + 1], payload));
        });
        // 6 readShioriHeadPrim(buf, flag): the Vita keeps every slot's header in one Serializer record,
        // [slot 0, ..., slot 19, checksums] (ShioriData.serialize).
        prim("MemoryCard", 6, [vita_file](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
            if (!is_byte_array(v, st[b + 1])) return Value::integer(SAVE_ERR_ARG);
            std::string payload;
            int rc = read_save(vita_file(v, "heads.bin"), KIND_HEAD, payload);
            return Value::integer(rc ? rc : fill_buffer(st[b + 1], payload));
        });
        // 7 writeShioriData(heads, body, slot): every slot's header (ShioriData.serialize) and this slot's body.
        prim("MemoryCard", 7, [vita_file](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
            const Value& slot = st[b + 3];
            if (slot.tag != Tag::Int || slot.i < 0 || slot.i >= SAVE_SLOTS) return Value::integer(SAVE_ERR_ARG);
            if (!is_byte_array(v, st[b + 1]) || !is_byte_array(v, st[b + 2])) return Value::integer(SAVE_ERR_ARG);
            char body[32];
            std::snprintf(body, sizeof body, "slot%02d.body", int(slot.i));
            // Body first: the headers only ever point at a body already on disk.
            bool ok = write_save(vita_file(v, body), KIND_BODY, bytes_of(st[b + 2])) &&
                      write_save(vita_file(v, "heads.bin"), KIND_HEAD, bytes_of(st[b + 1]));
            return Value::integer(ok ? 0 : SAVE_ERR_IO);
        });
        // 8 readShioriBody(buf, slot, checksum): the checksum is not checked.
        prim("MemoryCard", 8, [vita_file](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
            const Value& slot = st[b + 2];
            if (slot.tag != Tag::Int || slot.i < 0 || slot.i >= SAVE_SLOTS || !is_byte_array(v, st[b + 1]))
                return Value::integer(SAVE_ERR_ARG);
            char body[32];
            std::snprintf(body, sizeof body, "slot%02d.body", int(slot.i));
            std::string payload;
            int rc = read_save(vita_file(v, body), KIND_BODY, payload);
            return Value::integer(rc ? rc : fill_buffer(st[b + 1], payload));
        });
        // 9 selectDeleteAllSaveData: the console's "delete broken data" dialog; nothing is deleted here.
        prim("MemoryCard", 9, [](VM&, Thread&, std::vector<Value>&, size_t, Method&) { return Value::integer(0); });
        // 10 displaySysMsg, 11 waitSysMsgEnd: the console's own message box, chosen there by the card's status. The
        // port shows it in the game's own look instead: a script thread runs PortMessage.show(card, kind)
        // (port/script/PortMessage.scfs: a ConfirmDialog with the game's line for the status, until confirm or
        // back), and 11 answers true while that thread lives, so the caller's own `while (waitSysMsgEnd()) sleep(1)`
        // waits as on the console. The kind is the caller's: 1 LoadMenu (printStatusForLoad), 2 SaveMenu and
        // SystemSave (printStatusForSave), 0 anything else, MemoryCardCheck at boot (printStatus). Without the
        // port's scripts both end at once, as before.
        static Thread* message = nullptr;
        prim("MemoryCard", 10, [](VM& v, Thread& th, std::vector<Value>& st, size_t b, Method&) {
            ClassObj* cls = v.find_class("PortMessage");
            if (!cls) return st[b];
            int kind = 0;
            for (size_t i = th.frames.size(); i-- > 0;) {
                const Method* m = th.frames[i].method;
                if (!m || !m->cls || m->cls->name == "MemoryCard") continue;
                const std::string& n = m->cls->name;
                kind = n == "LoadMenu" ? 1 : (n == "SaveMenu" || n == "SystemSave") ? 2 : 0;
                break;
            }
            Thread* t = v.new_thread(v.make_obj(cls), "show", {st[b], Value::integer(kind)}, "thread");
            t->parent = &th;
            t->wake_tick = v.tick;
            t->start();
            message = t;
            return st[b];
        });
        prim("MemoryCard", 11, [](VM& v, Thread&, std::vector<Value>&, size_t, Method&) {
            if (!message) return Value::boolean(false);
            for (Thread* t : v.live_threads)
                if (t == message && !t->done) return Value::boolean(true);
            message = nullptr;
            return Value::boolean(false);
        });
    }
    // FIDELITY: semantic 0x81006D1C (fileReadBusy): the reader's busy count, an integer; the port reads at once, so 0
    // (the only caller loops while it == 1).
    prim("K2X_Script", 1, [](VM&, Thread&, std::vector<Value>&, size_t, Method&) { return Value::integer(0); });
    prim("K2X_Script", 2, [](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) -> Value {
        const Value& arg = st[b + 1];
        std::string name = arg.tag == Tag::Sym ? as_sym(arg)->name : as_str(arg)->b;
        ClassObj* c = v.find_class(name);
        if (!c) return Value();
        Value out;
        out.tag = Tag::Class;
        out.p = v.classes.at(name);
        return out;
    });
    prim("K2X_Script", 4, [](VM& v, Thread&, std::vector<Value>&, size_t, Method&) { return Value::integer(v.tick); });
    prim("K2X_Script", 3, [](VM&, Thread&, std::vector<Value>&, size_t, Method&) { return Value::boolean(true); });
    // 5 to 8 (getClock, setScrScl, setScrOrgY, unlockTrophy) do not exist on the PS2: the Vita system image's
    // K2X_Script has five class methods the PS2's doesn't (docs/technical/vita-cpk-format.md). Screen scale and
    // Y origin are the Vita's own display setup, handled by the port's own window instead; trophies have no PC
    // equivalent. Intentional no-ops, not stubs; setScreen (the sixth) calls into these but has no primitive of
    // its own to register.
    // 5 getClock: the save's time stamp, which the Vita's ShioriData.serialize puts in its `update` field and the
    // load list shows as MM/DD hh:mm: [month, day, hour, minute], the PS2 engine's order (it wrote them into the
    // serialized header itself). The PC's local time.
    prim("K2X_Script", 5, [](VM& v, Thread&, std::vector<Value>&, size_t, Method&) {
        // Test hook: AMG_FIXED_CLOCK="month,day,hour,minute" makes the time stamp the same in every run, so a replay that
        // saves and loads can be compared by picture.
        if (const char* fixed = std::getenv("AMG_FIXED_CLOCK")) {
            int mo = 0, d = 0, h = 0, mi = 0;
            if (std::sscanf(fixed, "%d,%d,%d,%d", &mo, &d, &h, &mi) == 4)
                return v.make_arr(v.find_class("Array"), {Value::integer(mo), Value::integer(d), Value::integer(h), Value::integer(mi)});
        }
        std::time_t now = std::time(nullptr);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        return v.make_arr(v.find_class("Array"), {Value::integer(local.tm_mon + 1), Value::integer(local.tm_mday),
                                                  Value::integer(local.tm_hour), Value::integer(local.tm_min)});
    });
    // 6 setScrScl(scale), 7 setScrOrgY(units): the Vita's view (gfx.hpp, VIEW_SCALE and VIEW_ORG_Y).
    prim("K2X_Script", 6, [](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
        const Value& a = st[b + 1];
        if (a.tag == Tag::Float) VIEW_SCALE = a.f;
        else if (a.tag == Tag::Int) VIEW_SCALE = double(a.i);
        if (std::getenv("AMG_TRACE_VIEW")) std::fprintf(stderr, "VIEW tick %lld setScrScl %g%c", (long long)v.tick, VIEW_SCALE, 10);
        return st[b];
    });
    prim("K2X_Script", 7, [](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
        const Value& a = st[b + 1];
        if (a.tag == Tag::Float) VIEW_ORG_Y = a.f;
        else if (a.tag == Tag::Int) VIEW_ORG_Y = double(a.i);
        if (std::getenv("AMG_TRACE_VIEW")) std::fprintf(stderr, "VIEW tick %lld setScrOrgY %g%c", (long long)v.tick, VIEW_ORG_Y, 10);
        return st[b];
    });
    prim("K2X_Script", 8, [](VM&, Thread&, std::vector<Value>& st, size_t b, Method&) { return st[b]; });

    // PS Vita system image: primitive numbers that moved (found by matching method names between the two images,
    // docs/technical/vita-cpk-format.md) and the classes only the Vita has.
    {
        // TouchPanel: the touch screen, played by the mouse (VM::touch, F5-8). Rectangles are (x, y, width,
        // height) in the scripts' units, origin at the centre of the screen and (x, y) the rectangle's CENTRE.
        // FIDELITY: read 0x81015674 / 0x810143BC (d1-misc.md 4.2): the engine doubles (x, y, w, h) into pixels, tests
        // left = 2x - w + 480 .. left + 2w (and the same about 272) inclusive on both sides, and consumes nothing, so
        // every rectangle that holds the tap answers true (the gallery's columns -175 ... 175 are centres 100 px apart).
        // 0 checkTap(rect): a tap inside the rect. It answers every rect in the frame it is first answered; how long
        // the Vita keeps a tap in its ring of six samples is not read (0x81013F62), so here it lasts that one frame.
        // 3 checkDrag(rect): the id of the drag that began inside the rect, 0 if none (TouchPanel.checkDrag() passes the
        // whole screen, (0, 0, 480, 272)); 4 checkDragEnd(id).
        // 5 getDragPressedPos, 6 getDragCurrentPos, 7 getDragDeltaVec: (id, axis), axis 0 horizontal and 1 vertical
        // (confirmed 2026-11-30 from the decompiled GalleryView: delta 0 is added to the picture's x, 1 to its y).
        // 2 checkHold, 8 and 9 pinch (the gallery's zoom), 14 and 15 rotation never start: a mouse has no pinch. The
        // positions and amounts of the pinch and the rotation (10 to 13, 16 to 19) answer 0.
        auto in_rect = [](const std::vector<Value>& st, size_t b, double px, double py) {
            double x = num(st[b + 1]), y = num(st[b + 2]), w = num(st[b + 3]), h = num(st[b + 4]);
            return px >= x - w / 2 && px < x + w / 2 && py >= y - h / 2 && py < y + h / 2;
        };
        prim("TouchPanel", 0, [in_rect](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
            const double x = num(st[b + 1]), y = num(st[b + 2]), w = num(st[b + 3]), h = num(st[b + 4]);
            const double px = v.touch.tap_x, py = v.touch.tap_y;
            const bool live = v.touch.tap_tick >= v.tick - 1 && (v.touch.tap_seen < 0 || v.touch.tap_seen == v.tick);
            const bool hit = live && px >= x - w / 2 && px <= x + w / 2 && py >= y - h / 2 && py <= y + h / 2;
            if (hit) v.touch.tap_seen = v.tick;
            return Value::boolean(hit);
        });
        prim("TouchPanel", 3, [in_rect](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
            bool begun = v.touch.drag_active && in_rect(st, b, v.touch.press_x, v.touch.press_y);
            // A float: the English patch's `getScreenDrag` keeps the id in a variable it starts at 0.0 and tests with `==`,
            // which is false for an integer 0 (found 2026-10-22); the gallery's `> 0` tests work on a float too.
            return Value::real(begun ? double(v.touch.drag_id) : 0.0);
        });
        prim("TouchPanel", 4, [](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
            // True once the drag with this id has ended; false for an id that never was one (nil, 0): the English
            // patch's `getScreenDrag` calls it with a variable it has not set yet and goes on to subtract from nothing
            // if it answers true (found 2026-10-22).
            const Value& arg = st[b + 1];
            int64_t id = (arg.tag == Tag::Int || arg.tag == Tag::Float) ? int64_t(num(arg)) : 0;
            return Value::boolean(id != 0 && !(v.touch.drag_active && id == v.touch.drag_id));
        });
        for (int n : {5, 6, 7})
            prim("TouchPanel", n, [n](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
                bool vertical = num(st[b + 2]) != 0;
                double press = vertical ? v.touch.press_y : v.touch.press_x, now = vertical ? v.touch.y : v.touch.x;
                return Value::real(n == 5 ? press : n == 6 ? now : now - press);
            });
        // 1 checkTap2(rect): a double tap inside the rect (a double click). FIDELITY: read 0x8101570A / 0x810144BC: the
        // same inclusive rectangle as checkTap, over the gesture ring (+0x1478, events 0x90 apart), taking an event
        // whose byte +0x1E is 2 or more (hypothesis: the tap count). The gallery waits a few frames after a single tap
        // before it acts on it, to let a second one come (GalleryView: checkTap2 changes the picture's pattern).
        prim("TouchPanel", 1, [](VM& v, Thread&, std::vector<Value>& st, size_t b, Method&) {
            const double x = num(st[b + 1]), y = num(st[b + 2]), w = num(st[b + 3]), h = num(st[b + 4]);
            const double px = v.touch.tap_x, py = v.touch.tap_y;
            return Value::boolean(v.touch.tap2_tick >= v.tick - 1 && px >= x - w / 2 && px <= x + w / 2 && py >= y - h / 2 && py <= y + h / 2);
        });
        for (int n : {2, 8, 9, 14, 15})
            prim("TouchPanel", n, [](VM&, Thread&, std::vector<Value>&, size_t, Method&) { return Value::boolean(false); });
        for (int n : {10, 11, 12, 13, 16, 17, 18, 19})
            prim("TouchPanel", n, [](VM&, Thread&, std::vector<Value>&, size_t, Method&) { return Value::integer(0); });
    }
}

}  // namespace amg
