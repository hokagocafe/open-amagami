#include "update_check.hpp"

#include "net.hpp"

#include <cstdlib>

#include <array>
#include <cstdio>

#ifndef AMG_VERSION
#define AMG_VERSION "dev"
#endif

namespace amg::update_check {

namespace {

// "v1.2.3" as three numbers; false if it is not a release tag.
bool parse(const std::string& tag, std::array<int, 3>& out) {
    out = {0, 0, 0};
    return tag.size() > 1 && tag[0] == 'v' && std::sscanf(tag.c_str() + 1, "%d.%d.%d", &out[0], &out[1], &out[2]) >= 2;
}

}  // namespace

const char* current() { return AMG_VERSION; }

bool is_newer(const std::string& tag) {
    if (std::getenv("AMG_UPDATE_TEST_TAG") && std::getenv("AMG_UPDATE_BASE")) return true;  // tests of the update itself
    std::array<int, 3> mine, theirs;
    return parse(current(), mine) && parse(tag, theirs) && theirs > mine;
}

std::string latest() {
    if (const char* t = std::getenv("AMG_UPDATE_TEST_TAG")) return std::getenv("AMG_UPDATE_BASE") ? t : "";
    std::array<int, 3> mine;
    if (!parse(current(), mine)) return "";  // a dev build has nothing to compare
    std::string error;
    const std::string body = net::http_get("https://api.github.com/repos/hokagocafe/open-amagami/releases/latest", error, 512 * 1024);
    // "tag_name": "v0.1.4" — the one field needed, so no JSON library.
    const size_t key = body.find("\"tag_name\"");
    if (key == std::string::npos) return "";
    const size_t open = body.find('"', body.find(':', key) + 1);
    const size_t close = open == std::string::npos ? open : body.find('"', open + 1);
    if (close == std::string::npos) return "";
    const std::string tag = body.substr(open + 1, close - open - 1);
    std::array<int, 3> theirs;
    return parse(tag, theirs) ? tag : "";
}

}  // namespace amg::update_check
