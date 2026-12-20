#include "util/paths.hpp"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace nesdr {
namespace fs = std::filesystem;

void ensureDir(const fs::path& p) {
    std::error_code ec;
    fs::create_directories(p, ec);
}

fs::path configDir() {
#ifdef _WIN32
    const char* appdata = std::getenv("APPDATA");
    fs::path base = appdata ? fs::path(appdata) : fs::current_path();
    auto dir = base / "nesdr-smart-v5";
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    fs::path base;
    if (xdg && *xdg) {
        base = fs::path(xdg);
    } else {
        const char* home = std::getenv("HOME");
        base = home ? fs::path(home) / ".config" : fs::current_path();
    }
    auto dir = base / "nesdr-smart-v5";
#endif
    ensureDir(dir);
    return dir;
}

fs::path dataDir() {
#ifdef _WIN32
    auto dir = configDir();
#else
    const char* xdg = std::getenv("XDG_DATA_HOME");
    fs::path base;
    if (xdg && *xdg) {
        base = fs::path(xdg);
    } else {
        const char* home = std::getenv("HOME");
        base = home ? fs::path(home) / ".local" / "share" : fs::current_path();
    }
    auto dir = base / "nesdr-smart-v5";
    ensureDir(dir);
#endif
    return dir;
}

fs::path recordingsDir() {
#ifdef _WIN32
    const char* profile = std::getenv("USERPROFILE");
    fs::path base = profile && *profile ? fs::path(profile) : fs::current_path();
    auto dir = base / "Documents" / "nesdr-smart-v5" / "Recordings";
#else
    const char* home = std::getenv("HOME");
    fs::path base = home && *home ? fs::path(home) : fs::current_path();
    auto dir = base / "Recordings" / "nesdr-smart-v5";
#endif
    ensureDir(dir);
    return dir;
}

fs::path bookmarksPath() {
    return configDir() / "bookmarks.json";
}

std::string timestampFilename(const std::string& prefix, const std::string& ext) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
#if defined(__MINGW32__)
    if (const std::tm* p = std::localtime(&t)) {
        tm = *p;
    }
#else
    localtime_s(&tm, &t);
#endif
#else
    localtime_r(&t, &tm);
#endif
    std::ostringstream oss;
    oss << prefix << "_" << std::put_time(&tm, "%Y%m%d_%H%M%S");
    if (!ext.empty() && ext.front() != '.') {
        oss << ".";
    }
    oss << ext;
    return oss.str();
}

}  // namespace nesdr
