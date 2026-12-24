#pragma once
// The route driver of the headless program (plan R3-2): plays the game from its state, not from the clock. Every tick it
// reads where the main script thread is (the map, a choice, a conversation, a question) and presses the buttons a player
// would press there; nothing in the scripts is changed. A route file says what to pick (docs/technical/testing.md,
// "Routes"); AMG_ROUTE=FILE turns it on, and without it the program is as before.
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "vm.hpp"

namespace amg {

class RouteDriver {
public:
    // Reads the route file; throws std::runtime_error with the line at fault.
    explicit RouteDriver(const std::string& path);
    void step(VM& vm);  // once per tick, before the scripts run; sets VM::route_mask

private:
    // The route
    int heroine_ = -1;                                    // the heroine whose nodes are taken when no named one is available
    std::vector<std::string> nodes_;                      // the named nodes; a node available earlier in the list goes first
    std::map<std::string, std::vector<int>> answers_;     // scene -> the answer of its first, second... choice (from 0)
    std::vector<std::string> avoid_;                      // name prefixes never picked by the default rule
    std::string goal_;                                    // the run stops when this scene has ended
    bool attack_ = true;                                  // take the conversation's special topic when it can hit
    int pace_ = 12;                                       // ticks between two presses that only move things on
    int64_t start_ = 60;                                  // the first tick with a press

    // The run
    std::string target_;       // the node the map cursor goes to; "pass" to let the time go by
    std::string scene_;        // the event running
    int choice_ = -1;          // the choice of that event being answered, from 0
    bool choosing_ = false, end_question_ = false, goal_seen_ = false, done_ = false;
    int day_ = -1, time_ = -1;
    std::pair<int, int> picked_at_{-1, -1};  // the day and time target_ was picked for
    int64_t last_press_ = 0;
    std::string where_, stuck_at_;
    int64_t where_since_ = 0;

    void press(VM& vm, int mask);
    void pace_press(VM& vm, int mask);
    void pick_node(VM& vm);
    void log(VM& vm, const std::string& line);
};

}  // namespace amg
