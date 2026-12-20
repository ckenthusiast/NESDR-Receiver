#pragma once

#include <string>

namespace nesdr {

struct HttpResponse {
    bool ok = false;
    int status = 0;
    std::string body;
    std::string error;
    std::string finalUrl;
};

// Portable HTTP GET. Windows uses WinHTTP. Linux uses libcurl when it was
// linked, otherwise a POSIX HTTP client, with the system `curl` binary as a
// fallback. HTTPS is handled by WinHTTP, libcurl, or system curl.
HttpResponse httpGet(const std::string& url, int timeoutSec = 30);

}  // namespace nesdr
