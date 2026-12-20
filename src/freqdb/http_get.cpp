#include "freqdb/http_get.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#if defined(NESDR_HAS_CURL) && NESDR_HAS_CURL
#include <curl/curl.h>
#endif

namespace nesdr {
namespace {

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimCopy(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

struct UrlParts {
    bool https = false;
    std::string host;
    std::string path = "/";
    int port = 80;
};

bool parseUrl(const std::string& url, UrlParts& out, std::string& error) {
    const auto scheme = url.find("://");
    if (scheme == std::string::npos) {
        error = "URL is missing a scheme";
        return false;
    }
    const std::string proto = lowerCopy(url.substr(0, scheme));
    if (proto == "https") {
        out.https = true;
        out.port = 443;
    } else if (proto == "http") {
        out.https = false;
        out.port = 80;
    } else {
        error = "Only http and https URLs are supported";
        return false;
    }
    std::string rest = url.substr(scheme + 3);
    const auto slash = rest.find('/');
    std::string hostport = slash == std::string::npos ? rest : rest.substr(0, slash);
    out.path = slash == std::string::npos ? "/" : rest.substr(slash);
    const auto colon = hostport.rfind(':');
    if (colon != std::string::npos && hostport.find(']') == std::string::npos) {
        out.host = hostport.substr(0, colon);
        out.port = std::atoi(hostport.substr(colon + 1).c_str());
    } else {
        out.host = hostport;
    }
    if (out.host.empty() || out.port <= 0) {
        error = "URL host is empty";
        return false;
    }
    return true;
}

std::string headerValue(const std::string& headers, const std::string& name) {
    const std::string want = lowerCopy(name);
    std::istringstream in(headers);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const auto colon = line.find(':');
        if (colon == std::string::npos) continue;
        if (lowerCopy(line.substr(0, colon)) == want) return trimCopy(line.substr(colon + 1));
    }
    return {};
}

std::string decodeChunked(const std::string& body) {
    std::string out;
    size_t i = 0;
    while (i < body.size()) {
        const auto nl = body.find("\r\n", i);
        if (nl == std::string::npos) break;
        const unsigned long n = std::strtoul(body.substr(i, nl - i).c_str(), nullptr, 16);
        i = nl + 2;
        if (n == 0) break;
        if (i + n > body.size()) break;
        out.append(body, i, n);
        i += n;
        if (i + 1 < body.size() && body[i] == '\r') i += 2;
    }
    return out;
}

HttpResponse finishHttp(int status, const std::string& headers, std::string body, const std::string& url) {
    HttpResponse r;
    r.status = status;
    r.finalUrl = url;
    if (lowerCopy(headerValue(headers, "Transfer-Encoding")).find("chunked") != std::string::npos) {
        body = decodeChunked(body);
    }
    r.body = std::move(body);
    r.ok = status >= 200 && status < 300 && !r.body.empty();
    if (!r.ok) {
        r.error = "HTTP " + std::to_string(status);
        if (r.body.empty() && status >= 200 && status < 300) r.error = "Empty response";
    }
    return r;
}

#if defined(NESDR_HAS_CURL) && NESDR_HAS_CURL
size_t curlWrite(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}

HttpResponse curlLibGet(const std::string& url, int timeoutSec) {
    HttpResponse r;
    CURL* curl = curl_easy_init();
    if (!curl) {
        r.error = "libcurl init failed";
        return r;
    }
    std::string body;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(timeoutSec));
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "nesdr-smart-v5");
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWrite);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);
    const CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    char* finalUrl = nullptr;
    curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &finalUrl);
    curl_easy_cleanup(curl);
    r.status = static_cast<int>(status);
    r.body = std::move(body);
    r.finalUrl = finalUrl ? finalUrl : url;
    r.ok = rc == CURLE_OK && status >= 200 && status < 300 && !r.body.empty();
    if (!r.ok) r.error = rc == CURLE_OK ? ("HTTP " + std::to_string(status)) : curl_easy_strerror(rc);
    return r;
}
#endif

HttpResponse systemCurlGet(const std::string& url, int timeoutSec) {
    HttpResponse r;
    const auto tmp = std::filesystem::temp_directory_path() /
                     ("nesdr-eibi-" + std::to_string(static_cast<long long>(std::time(nullptr))) + ".bin");
#ifdef _WIN32
    std::string cmd = "curl.exe -fsSL --max-time " + std::to_string(timeoutSec) +
                      " -A nesdr-smart-v5 -o \"" + tmp.string() + "\" \"" + url + "\"";
#else
    std::string cmd = "curl -fsSL --max-time " + std::to_string(timeoutSec) +
                      " -A nesdr-smart-v5 -o '" + tmp.string() + "' '" + url + "'";
#endif
    const int rc = std::system(cmd.c_str());
    std::ifstream in(tmp, std::ios::binary);
    if (rc == 0 && in) {
        std::ostringstream ss;
        ss << in.rdbuf();
        r.body = ss.str();
        r.ok = !r.body.empty();
        r.status = r.ok ? 200 : 0;
        r.finalUrl = url;
        if (!r.ok) r.error = "curl returned an empty body";
    } else {
        r.error = "system curl failed";
    }
    std::error_code ec;
    std::filesystem::remove(tmp, ec);
    return r;
}

#ifdef _WIN32
std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

HttpResponse winHttpGet(const std::string& url, int timeoutSec) {
    HttpResponse r;
    UrlParts parts;
    if (!parseUrl(url, parts, r.error)) return r;
    HINTERNET session = WinHttpOpen(L"nesdr-smart-v5", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        r.error = "WinHTTP open failed";
        return r;
    }
    const int timeoutMs = std::max(1, timeoutSec) * 1000;
    WinHttpSetTimeouts(session, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    HINTERNET connect = WinHttpConnect(session, widen(parts.host).c_str(), static_cast<INTERNET_PORT>(parts.port), 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        r.error = "WinHTTP connect failed";
        return r;
    }
    DWORD flags = parts.https ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET request = WinHttpOpenRequest(connect, L"GET", widen(parts.path).c_str(), nullptr, WINHTTP_NO_REFERER,
                                           WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!request) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        r.error = "WinHTTP request failed";
        return r;
    }
    BOOL sent = WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (!sent || !WinHttpReceiveResponse(request, nullptr)) {
        WinHttpCloseHandle(request);
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        r.error = "WinHTTP send failed";
        return r;
    }
    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                        &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
    std::string body;
    for (;;) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(request, &avail) || avail == 0) break;
        std::string chunk(avail, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(request, chunk.data(), avail, &read) || read == 0) break;
        body.append(chunk.data(), read);
    }
    WinHttpCloseHandle(request);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
    r.status = static_cast<int>(status);
    r.body = std::move(body);
    r.finalUrl = url;
    r.ok = status >= 200 && status < 300 && !r.body.empty();
    if (!r.ok) r.error = "HTTP " + std::to_string(status);
    return r;
}
#else
bool setTimeout(int fd, int timeoutSec) {
    timeval tv{};
    tv.tv_sec = std::max(1, timeoutSec);
    tv.tv_usec = 0;
    return setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) == 0 &&
           setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) == 0;
}

HttpResponse posixHttpGet(const std::string& url, int timeoutSec) {
    HttpResponse r;
    UrlParts parts;
    if (!parseUrl(url, parts, r.error)) return r;
    if (parts.https) {
        r.error = "POSIX client cannot fetch HTTPS";
        return r;
    }
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = AF_UNSPEC;
    addrinfo* res = nullptr;
    const std::string port = std::to_string(parts.port);
    if (getaddrinfo(parts.host.c_str(), port.c_str(), &hints, &res) != 0 || !res) {
        r.error = "DNS lookup failed for " + parts.host;
        return r;
    }
    int fd = -1;
    for (addrinfo* ai = res; ai; ai = ai->ai_next) {
        fd = static_cast<int>(socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol));
        if (fd < 0) continue;
        setTimeout(fd, timeoutSec);
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        r.error = "Connection failed to " + parts.host;
        return r;
    }
    std::ostringstream req;
    req << "GET " << parts.path << " HTTP/1.1\r\n"
        << "Host: " << parts.host << "\r\n"
        << "User-Agent: nesdr-smart-v5\r\n"
        << "Accept: */*\r\n"
        << "Accept-Encoding: identity\r\n"
        << "Connection: close\r\n\r\n";
    const std::string wire = req.str();
    size_t sent = 0;
    while (sent < wire.size()) {
        const ssize_t n = send(fd, wire.data() + sent, wire.size() - sent, 0);
        if (n <= 0) {
            close(fd);
            r.error = "HTTP send failed";
            return r;
        }
        sent += static_cast<size_t>(n);
    }
    std::string raw;
    char buf[4096];
    for (;;) {
        const ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            close(fd);
            r.error = "HTTP receive failed";
            return r;
        }
        if (n == 0) break;
        raw.append(buf, static_cast<size_t>(n));
        if (raw.size() > 8 * 1024 * 1024) break;
    }
    close(fd);
    const auto split = raw.find("\r\n\r\n");
    if (split == std::string::npos) {
        r.error = "HTTP response was truncated";
        return r;
    }
    const std::string headers = raw.substr(0, split);
    std::string body = raw.substr(split + 4);
    int status = 0;
    if (headers.size() >= 12) status = std::atoi(headers.c_str() + 9);
    if (status >= 300 && status < 400) {
        const std::string loc = headerValue(headers, "Location");
        if (!loc.empty() && loc != url) return httpGet(loc, timeoutSec);
    }
    return finishHttp(status, headers, std::move(body), url);
}
#endif

}  // namespace

HttpResponse httpGet(const std::string& url, int timeoutSec) {
#ifdef _WIN32
    HttpResponse r = winHttpGet(url, timeoutSec);
    if (r.ok) return r;
#if defined(NESDR_HAS_CURL) && NESDR_HAS_CURL
    HttpResponse c = curlLibGet(url, timeoutSec);
    if (c.ok) return c;
#endif
    HttpResponse f = systemCurlGet(url, timeoutSec);
    if (f.ok) return f;
    if (r.error.empty()) r.error = f.error;
    return r;
#else
#if defined(NESDR_HAS_CURL) && NESDR_HAS_CURL
    HttpResponse c = curlLibGet(url, timeoutSec);
    if (c.ok) return c;
#endif
    if (url.rfind("https://", 0) != 0) {
        HttpResponse p = posixHttpGet(url, timeoutSec);
        if (p.ok) return p;
        HttpResponse f = systemCurlGet(url, timeoutSec);
        if (f.ok) return f;
        if (!p.error.empty()) return p;
        return f;
    }
    return systemCurlGet(url, timeoutSec);
#endif
}

}  // namespace nesdr
