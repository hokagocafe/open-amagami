#pragma once

// HTTP for the update check and the updater (D-059, LX-15): WinHTTP on Windows, the system's curl elsewhere (every Linux desktop
// has it, and it brings the system's certificates and proxy settings).

#include <cstddef>
#include <string>

namespace amg::net {

// A GET that follows redirects. The body, or "" and a short `error` (no connection, the server's status, too big).
std::string http_get(const std::string& url, std::string& error, size_t max_bytes = 64u * 1024 * 1024);

}  // namespace amg::net
