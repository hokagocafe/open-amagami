#include "route.hpp"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <tuple>

namespace amg {

namespace {

// The machine's button masks (VM::to_script_buttons).
constexpr int CONFIRM = 32, CANCEL = 64, START = 2048, UP = 4096, RIGHT = 8192, DOWN = 16384, LEFT = 32768;
constexpr int64_t PASS_X = 32, PASS_Y = 33, MAP_W = 65;  // the map's cell for "advance the time"
constexpr int64_t STUCK_TICKS = 20000;                   // the same place for this long is reported once

const Value* named(const std::vector<std::pair<int, std::string>>& names, const std::vector<Value>& iv, const char* name) {
    for (const auto& [slot, n] : names)
        if (n == name && slot >= 0 && size_t(slot) < iv.size()) return &iv[size_t(slot)];
    return nullptr;
}

const Value* field(const Value& obj, const char* name) {
    if (obj.tag != Tag::Obj) return nullptr;
    const auto* o = static_cast<const ObjObj*>(obj.p.get());
    for (ClassObj* c = o->cls; c; c = c->parent)
        if (c->src)
            if (const Value* v = named(c->src->instance_vars, o->iv, name)) return v;
    return nullptr;
}

const Value* class_field(VM& vm, const char* cls, const char* name) {
    ClassObj* c = vm.find_class(cls);
    return c && c->src ? named(c->src->class_vars, c->iv, name) : nullptr;
}

int64_t int_of(const Value* v, int64_t fallback = -1) {
    if (v && v->tag == Tag::Int) return v->i;
    if (v && v->tag == Tag::Float) return int64_t(v->f);
    return fallback;
}

const std::vector<Value>* items(const Value* v) {
    return v && v->tag == Tag::Arr ? &static_cast<const ArrObj*>(v->p.get())->items : nullptr;
}

const Value* at(const Value* arr, int64_t i) {  // an Array's item, or a Vector's (the game's class, over `anArray`)
    if (arr && arr->tag == Tag::Obj) arr = field(*arr, "anArray");
    const auto* a = items(arr);
    return a && i >= 0 && size_t(i) < a->size() ? &(*a)[size_t(i)] : nullptr;
}

std::string text(const Value* v) {
    return v && v->tag == Tag::Str ? static_cast<const StrObj*>(v->p.get())->b : std::string();
}

bool is_method(const Frame& f, const char* cls, const char* name) {
    return f.method->cls->name == cls && f.method->name == name;
}

// A map node (EventNode): what EventNode.isExecutable reads.
struct Node {
    std::string name;
    int64_t x = 0, y = 0, category = -1, last_day = 0;
    bool executable = false;
};

Node node_of(const Value& v, int64_t date, int64_t time) {
    Node n;
    const Value* param = field(v, "param");
    n.name = text(at(param, 0));
    if (n.name.empty()) return n;
    const Value* pos = field(v, "pos");
    n.x = int_of(at(pos, 0));
    n.y = int_of(at(pos, 1));
    n.category = int_of(field(v, "ctg"));
    n.last_day = int_of(at(param, 7), 99);
    // checkDate: open, not broken, and its first day has come
    if (n.x < 0 || int_of(field(v, "state")) != 1 || int_of(field(v, "subst"), 1) == 0 || date < int_of(at(param, 6), 0)) return n;
    int64_t column = -1;
    if (date > 40 || date % 7 == 0) column = 13;  // GameParam.isHoliday
    else if (time == 5) column = 9;
    else if (time == 6) column = 10;
    else if (time == 8) column = 11;
    else if (time == 9) column = 12;
    n.executable = column >= 0 && int_of(at(param, column), 1) != 0;
    return n;
}

std::vector<Node> executable_nodes(VM& vm, int64_t date, int64_t time) {
    std::vector<Node> out;
    if (const auto* grid = items(class_field(vm, "EventNode", "nodeMap")))
        for (const Value& v : *grid)
            if (v.tag == Tag::Obj) {
                Node n = node_of(v, date, time);
                if (n.executable) out.push_back(std::move(n));
            }
    return out;
}

bool starts_with(const std::string& s, const std::string& prefix) { return s.compare(0, prefix.size(), prefix) == 0; }

}  // namespace

RouteDriver::RouteDriver(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("route: cannot read " + path);
    std::string line;
    for (int n = 1; std::getline(in, line); ++n) {
        std::istringstream words(line.substr(0, line.find('#')));
        std::string key, name;
        if (!(words >> key)) continue;
        const auto fail = [&](const std::string& why) {
            throw std::runtime_error("route: " + path + ":" + std::to_string(n) + ": " + why);
        };
        bool ok = true;
        if (key == "heroine") ok = bool(words >> heroine_) && heroine_ >= 1 && heroine_ <= 6;
        else if (key == "node") {
            if ((ok = bool(words >> name))) nodes_.push_back(name);
        } else if (key == "avoid") {
            if ((ok = bool(words >> name))) avoid_.push_back(name);
        } else if (key == "goal") ok = bool(words >> goal_);
        else if (key == "pace") ok = bool(words >> pace_) && pace_ >= 2;
        else if (key == "start") ok = bool(words >> start_) && start_ >= 0;
        else if (key == "topics") {
            ok = bool(words >> name) && (name == "attack" || name == "talk");
            attack_ = name == "attack";
        } else if (key == "answer") {
            std::vector<int> list;
            ok = bool(words >> name);
            for (int i; ok && words >> i;) list.push_back(i);
            ok = ok && !list.empty() && words.eof() && *std::min_element(list.begin(), list.end()) >= 0;
            if (ok) answers_[name] = list;
        } else fail("unknown word '" + key + "'");
        if (!ok) fail("bad value for '" + key + "'");
        words.clear();
        if (words >> name) fail("extra words after '" + key + "'");
    }
    // The timing can be moved from outside, to show that a route does not depend on it (tools/route.py --pace, --start).
    if (const char* p = std::getenv("AMG_ROUTE_PACE")) pace_ = std::max(2, std::atoi(p));
    if (const char* p = std::getenv("AMG_ROUTE_START")) start_ = std::atoll(p);
}

void RouteDriver::log(VM& vm, const std::string& line) {
    std::printf("ROUTE tick=%lld %s\n", (long long)vm.tick, line.c_str());
    std::fflush(stdout);
}

// A press lasts one tick, and the next tick is always a release: the scripts read edges (ControlPad.trig).
void RouteDriver::press(VM& vm, int mask) {
    if (vm.route_prev || vm.tick < start_) return;
    vm.route_mask = mask;
    last_press_ = vm.tick;
}

void RouteDriver::pace_press(VM& vm, int mask) {
    if (vm.tick - last_press_ >= pace_) press(vm, mask);
}

// The node to go to: the first of the route's list that can be run now; else one of the heroine's (events before
// conversations, the one that closes first); else let the time pass, or any node when the map refuses to pass.
void RouteDriver::pick_node(VM& vm) {
    const std::vector<Node> open = executable_nodes(vm, day_, time_);
    const char* by = "route";
    target_.clear();
    for (const std::string& want : nodes_)
        for (const Node& n : open)
            if (target_.empty() && n.name == want) target_ = want;
    const Value* pass = at(class_field(vm, "EventNode", "nodeMap"), PASS_Y * MAP_W + PASS_X);
    const bool can_pass = int_of(pass) == 0 && day_ != 41 && !(day_ > 0 && day_ % 7 == 0);
    if (target_.empty()) {
        const Node* best = nullptr;
        const auto conversation = [](const Node& n) { return n.name.size() > 7 && n.name.compare(6, 2, "ec") == 0; };
        for (const Node& n : open) {
            if (std::any_of(avoid_.begin(), avoid_.end(), [&](const std::string& p) { return starts_with(n.name, p); })) continue;
            if (can_pass && n.category != heroine_) continue;
            const auto rank = [&](const Node& k) {
                return std::make_tuple(k.category != heroine_, conversation(k), k.last_day, k.name);
            };
            if (!best || rank(n) < rank(*best)) best = &n;
        }
        if (best) {
            target_ = best->name;
            by = best->category == heroine_ ? "heroine" : "any";
        } else if (can_pass) {
            target_ = "pass";
            by = "default";
        }
    }
    std::string names;
    for (const Node& n : open) names += (names.empty() ? "" : ",") + n.name;
    log(vm, "map day=" + std::to_string(day_) + " time=" + std::to_string(time_) + " pick=" + (target_.empty() ? "none" : target_) +
                " by=" + by + " open=" + (names.empty() ? "-" : names));
}

void RouteDriver::step(VM& vm) {
    vm.route_prev = vm.route_mask;
    vm.route_mask = 0;
    if (done_) {
        vm.max_steps = 0;  // as --ticks: every script thread ends at its next instruction
        return;
    }
    Thread* t = nullptr;
    for (Thread* th : vm.live_threads)
        if (!th->done && th->label == "main") t = th;
    if (!t || t->frames.empty()) return;

    // The clock, and the heroine's standing when a day begins.
    const int day = int(int_of(class_field(vm, "GameParam", "date"))), time = int(int_of(class_field(vm, "GameParam", "time")));
    if (day != day_ && day >= 0) {
        std::string line = "day " + std::to_string(day);
        if (heroine_ > 0)
            if (const Value* list = class_field(vm, "Heroine", "hlist"))
                if (const Value* h = at(list, heroine_ - 1); h && h->tag == Tag::Obj) {
                    // favor: how full her gauge is; at its top the special topic is offered (KaiwaMain.scriptMain)
                    const Value* stack = at(field(*h, "favor"), int_of(field(*h, "level")));
                    const int64_t depth = stack && stack->tag == Tag::Obj ? int_of(field(*stack, "tailIndex"), 0) : 0;
                    line += " level=" + std::to_string(int_of(field(*h, "level"))) + " star=" + std::to_string(int_of(field(*h, "star"))) + "+" +
                            std::to_string(int_of(field(*h, "newStar"))) + " tension=" + std::to_string(int_of(field(*h, "tension"))) +
                            " favor=" + std::to_string(depth) + "/" + std::to_string(int_of(field(*h, "fgMax")));
                }
        log(vm, line);
    }
    day_ = day;
    time_ = time;

    // The event running: the argument of K2X_Script.execEvent, and its choices counted from 0.
    std::string scene;
    const Frame *map = nullptr, *select = nullptr, *wait_select = nullptr, *topics = nullptr, *talk = nullptr, *talking = nullptr,
                *confirm_node = nullptr, *confirm_pass = nullptr, *top = nullptr;
    bool name_entry = false;
    for (size_t i = t->frames.size(); i-- > 0;) {
        const Frame& f = t->frames[i];
        if (!f.method || !f.method->cls || f.base >= t->stack.size()) continue;
        const std::string& cls = f.method->cls->name;
        const std::string& m = f.method->name;
        if (!top && cls != "ControlPad" && m != "sleep" && m != "mySleep") top = &f;
        if (!wait_select && is_method(f, "Selector", "waitSelect")) wait_select = &f;
        if (!select && cls == "TextWindow" && m == "select" && f.method->args == 3) select = &f;
        if (!topics && is_method(f, "KaiwaMain", "wadaiSelect")) topics = &f;
        if (!talking && is_method(f, "KaiwaMain", "doTalk")) talking = &f;
        if (!talk && is_method(f, "KaiwaMain", "scriptMain")) talk = &f;
        if (!map && cls == "NodeMapMain" && (m == "selectNode" || m == "selectProlog")) map = &f;
        if (!confirm_node && is_method(f, "NodeMapMain", "confirmExec")) confirm_node = &f;
        if (!confirm_pass && is_method(f, "NodeMapMain", "confirmPass")) confirm_pass = &f;
        if (cls == "NameEntry") name_entry = true;
        if (scene.empty() && m == "execEvent" && f.method->args == 1 && f.base + 1 < t->stack.size()) scene = text(&t->stack[f.base + 1]);
    }
    if (scene != scene_) {
        if (goal_seen_) {
            log(vm, "goal " + goal_ + " ended");
            goal_.clear();
            goal_seen_ = false;
            done_ = true;
        }
        if (!scene.empty()) log(vm, "scene " + scene + " day=" + std::to_string(day_) + " time=" + std::to_string(time_));
        goal_seen_ = !goal_.empty() && scene == goal_;
        scene_ = scene;
        choice_ = -1;
        choosing_ = false;
    }
    if (!top) return;
    const std::string where = top->method->cls->name + "." + top->method->name;
    if (where != where_) {
        where_ = where;
        where_since_ = vm.tick;
    }
    if (vm.tick - where_since_ > STUCK_TICKS && stuck_at_ != where) {
        stuck_at_ = where;
        log(vm, "stuck at " + where);
    }
    const auto local = [&](const Frame* f, int k) -> const Value* {  // k from 0: the arguments first, then the locals
        const size_t i = f->base + 1 + size_t(k);
        return i < t->stack.size() ? &t->stack[i] : nullptr;
    };

    // --- a choice -----------------------------------------------------------------------------------------------------
    if (select) {
        if (!choosing_) {
            choosing_ = true;
            ++choice_;
        }
        const Value* selector = field(t->stack[select->base], "selector");
        if (!selector || selector->tag == Tag::Nil) {  // the answers are on screen; a direction starts the selection
            press(vm, DOWN);
            return;
        }
        if (!wait_select) return;
        const int64_t columns = int_of(local(select, 0), 1), rows = std::max<int64_t>(1, int_of(local(select, 1), 1));
        const Value* limit = local(select, 2);  // how many answers, or an array of which ones can be taken
        const auto* allowed = items(limit);
        const int64_t count = allowed ? int64_t(allowed->size()) : std::min(int_of(limit, columns * rows), columns * rows);
        int64_t want = 0;
        const char* by = "default";
        const auto found = answers_.find(scene_);
        if (found != answers_.end() && size_t(choice_) < found->second.size()) {
            want = found->second[size_t(choice_)];
            by = "route";
        }
        const auto can = [&](int64_t i) { return i >= 0 && i < count && (!allowed || (*allowed)[size_t(i)].truthy()); };
        if (!can(want)) {
            by = by[0] == 'r' ? "refused" : by;  // the route's answer cannot be taken here: said, and the first one is
            want = 0;
            while (want < count && !can(want)) ++want;
        }
        const int64_t x = int_of(field(*selector, "curX"), 0), y = int_of(field(*selector, "curY"), 0);
        if (x < want / rows) press(vm, RIGHT);
        else if (x > want / rows) press(vm, LEFT);
        else if (y < want % rows) press(vm, DOWN);
        else if (y > want % rows) press(vm, UP);
        else if (!vm.route_prev) {
            press(vm, CONFIRM);
            if (vm.route_mask)
                log(vm, "answer scene=" + (scene_.empty() ? "-" : scene_) + " choice=" + std::to_string(choice_) + " pick=" + std::to_string(want) +
                            " of=" + std::to_string(count) + " by=" + by);
        }
        return;
    }
    choosing_ = false;

    // --- a conversation: the topic --------------------------------------------------------------------------------------
    if (topics && talk) {
        const Value* panel = local(topics, 0);
        const Value* heroine = local(talk, 0);
        const int64_t scene_map = int_of(local(talk, 1), 0), tension = int_of(local(talk, 3), 1), turn = int_of(local(talk, 5), 0);
        const Value* targets = at(at(at(field(t->stack[talk->base], "turnMap"), 2 - tension), turn), 0);
        const Value* hits = at(at(field(*heroine, "kaiwaHit"), scene_map), tension);
        const Value* attack = field(*panel, "attack");
        int64_t want = -1, best = INT64_MIN;
        if (const auto* list = items(targets))
            for (size_t i = 0; i < list->size(); ++i) {
                const int64_t topic = int_of(at(&(*list)[i], 0), 0) % 1000 / 100, result = int_of(at(&(*list)[i], 1), -9);
                int64_t score;
                if (topic == 0) {
                    if (!attack_ || !attack || !attack->truthy()) continue;
                    score = 100;
                } else {
                    if ((int_of(hits, 0) >> (turn * 5 + int64_t(i))) & 1) continue;  // already heard: it would miss
                    // Results 0 and 1 fill the gauge, 1 also raises the tension; above 2 she runs away.
                    score = result == 1 ? (tension < 2 ? 50 : 10) : result == 0 ? 40 : result > 1 ? 20 : 0;
                }
                if (score > best) {
                    best = score;
                    want = topic;
                }
            }
        if (want < 0) want = 1;
        const int64_t cur = int_of(field(*panel, "wadai"), 0);
        if (cur != want) {
            press(vm, (want - cur + 10) % 10 <= 5 ? RIGHT : LEFT);
        } else if (!vm.route_prev) {
            press(vm, CONFIRM);
            if (vm.route_mask)
                log(vm, "topic scene=" + scene_ + " turn=" + std::to_string(turn) + " tension=" + std::to_string(tension) + " pick=" + std::to_string(want));
        }
        return;
    }
    if (talk && !talking) return;  // between two topics: a press here would be read by the next selection

    // --- the map --------------------------------------------------------------------------------------------------------
    if (map) {
        if (confirm_node || confirm_pass) {  // "run this?", "advance the time?": yes only for the place chosen
            if (!is_method(t->frames.back(), "ControlPad", "wait") && t->frames.back().method->cls->name != "ControlPad" &&
                top != confirm_node && top != confirm_pass)
                return;
            bool right = confirm_pass && target_ == "pass";
            if (confirm_node)
                if (const Value* n = local(confirm_node, 0)) right = text(at(field(*n, "param"), 0)) == target_;
            pace_press(vm, right ? CONFIRM : CANCEL);
            return;
        }
        if (top != map) return;
        const Value* view = class_field(vm, "K2X_Script", "MAP");
        if (!view || !field(*view, "actFlag") || !field(*view, "actFlag")->truthy()) return;
        if (target_.empty() || picked_at_ != std::make_pair(day_, time_)) {
            pick_node(vm);
            picked_at_ = {day_, time_};
        }
        if (target_ == "pass") {
            pace_press(vm, CANCEL);
            return;
        }
        for (const Node& n : executable_nodes(vm, day_, time_)) {
            if (n.name != target_) continue;
            const int64_t x = int_of(field(*view, "posX")), y = int_of(field(*view, "posY"));
            if (x != n.x) press(vm, x < n.x ? RIGHT : LEFT);
            else if (y != n.y) press(vm, y < n.y ? DOWN : UP);
            else press(vm, CONFIRM);
            return;
        }
        return;
    }
    target_.clear();

    // --- the rest ------------------------------------------------------------------------------------------------------
    if (is_method(*top, "GameMain", "mainLoop")) {  // the bad end's "go back to this morning?": no, let the game end
        if (!end_question_) log(vm, "end the game offers to go back to the morning; day=" + std::to_string(day_));
        end_question_ = true;
        pace_press(vm, CANCEL);
        return;
    }
    if (name_entry) {  // Start asks to accept the names; the question takes confirm
        pace_press(vm, is_method(*top, "NameEntry", "scriptMain") ? START : CONFIRM);
        return;
    }
    static const std::set<std::string> leave = {"FavorCheck", "SaveMenu", "LoadMenu", "HistoryMain"};  // closed by cancel only
    pace_press(vm, leave.count(top->method->cls->name) ? CANCEL : CONFIRM);
}

}  // namespace amg
