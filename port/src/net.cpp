#include "net.hpp"

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include "ui_text.hpp"
#else
#include <cstdio>
#endif

namespace amg::net {

#ifdef _WIN32
std::string http_get(const std::string& url, std::string& error, size_t max_bytes) {
    const std::wstring wide = ui::wide(url);
    URL_COMPONENTS parts = {};
    parts.dwStructSize = sizeof parts;
    wchar_t host[256] = {}, path[2048] = {};
    parts.lpszHostName = host;
    parts.dwHostNameLength = 256;
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wide.c_str(), 0, 0, &parts)) {
        error = "bad address";
        return "";
    }
    std::string body;
    HINTERNET session = WinHttpOpen(L"open-amagami", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET connect = session ? WinHttpConnect(session, host, parts.nPort, 0) : nullptr;
    const DWORD flags = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = connect ? WinHttpOpenRequest(connect, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags) : nullptr;
    bool ok = false;
    if (request) {
        WinHttpSetTimeouts(request, 10000, 10000, 20000, 20000);
        if (WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) && WinHttpReceiveResponse(request, nullptr)) {
            DWORD status = 0, size = sizeof status;
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                                WINHTTP_NO_HEADER_INDEX);
            if (status != 200) {
                error = "the server answered " + std::to_string(status);
            } else {
                char chunk[16384];
                DWORD got = 0;
                ok = true;
                while (WinHttpReadData(request, chunk, sizeof chunk, &got) && got > 0) {
                    body.append(chunk, got);
                    if (body.size() > max_bytes) {
                        ok = false;
                        error = "the download is too big";
                        break;
                    }
                }
            }
        } else {
            error = "no connection";
        }
    } else {
        error = "no connection";
    }
    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    if (session) WinHttpCloseHandle(session);
    return ok ? body : "";
}
#else
std::string http_get(const std::string& url, std::string& error, size_t max_bytes) {
    // The address is quoted for the shell; one that holds a quote is refused rather than escaped.
    if (url.find('\'') != std::string::npos || url.rfind("http", 0) != 0) {
        error = "bad address";
        return "";
    }
    const std::string command = "curl -fsSL --connect-timeout 10 --max-time 120 -A open-amagami -H 'Accept: application/vnd.github+json' '" + url + "' 2>/dev/null";
    FILE* pipe = popen(command.c_str(), "r");
    if (!pipe) {
        error = "curl could not be run";
        return "";
    }
    std::string body;
    char chunk[16384];
    bool too_big = false;
    for (size_t got; (got = fread(chunk, 1, sizeof chunk, pipe)) > 0;) {
        body.append(chunk, got);
        if (body.size() > max_bytes) {
            too_big = true;
            break;
        }
    }
    const int status = pclose(pipe);
    if (too_big) {
        error = "the download is too big";
        return "";
    }
    if (status != 0) {
        error = status == 127 * 256 ? "curl is not installed" : "no connection or the server refused";
        return "";
    }
    return body;
}
#endif

}  // namespace amg::net
