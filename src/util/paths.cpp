#include "util/paths.hpp"

#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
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

fs::path downloadsDir() {
#ifdef _WIN32
    const char* profile = std::getenv("USERPROFILE");
    fs::path base = profile && *profile ? fs::path(profile) : fs::current_path();
    auto dir = base / "Downloads";
#else
    fs::path dir;
    const char* home = std::getenv("HOME");
    const fs::path homePath = home && *home ? fs::path(home) : fs::current_path();
    const char* xdgConfig = std::getenv("XDG_CONFIG_HOME");
    const fs::path userDirs = (xdgConfig && *xdgConfig ? fs::path(xdgConfig) : homePath / ".config") / "user-dirs.dirs";
    std::ifstream in(userDirs);
    std::string line;
    while (in && std::getline(in, line)) {
        const std::string key = "XDG_DOWNLOAD_DIR=";
        if (line.rfind(key, 0) != 0) continue;
        std::string value = line.substr(key.size());
        if (!value.empty() && value.front() == '"') value.erase(value.begin());
        if (!value.empty() && value.back() == '"') value.pop_back();
        const std::string homeToken = "$HOME";
        if (value.rfind(homeToken, 0) == 0) value.replace(0, homeToken.size(), homePath.string());
        if (!value.empty()) dir = value;
        break;
    }
    if (dir.empty()) dir = homePath / "Downloads";
#endif
    ensureDir(dir);
    return dir;
}

fs::path bookmarksPath() {
    return configDir() / "bookmarks.json";
}

fs::path defaultWavDownloadPath(const fs::path& source) {
    const fs::path name = source.filename().empty() ? fs::path("recording.wav") : source.filename();
    return downloadsDir() / name;
}

bool copyWavDownload(const fs::path& source, const fs::path& destIn, std::string& error) {
    error.clear();
    std::error_code ec;
    if (source.empty() || !fs::exists(source, ec) || !fs::is_regular_file(source, ec)) {
        error = "Recording file is missing";
        return false;
    }
    fs::path dest = destIn;
    if (dest.empty()) dest = defaultWavDownloadPath(source);
    if (dest.parent_path().empty()) dest = fs::current_path() / dest;
    if (fs::exists(dest, ec) && fs::is_directory(dest, ec)) dest /= source.filename();
    if (dest.extension().empty()) dest += ".wav";
    if (fs::exists(dest, ec) && fs::equivalent(source, dest, ec)) {
        error = "Choose a different folder so the original recording stays in place";
        return false;
    }
    ensureDir(dest.parent_path());
    fs::copy_file(source, dest, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        error = "Could not save WAV: " + ec.message();
        return false;
    }
    if (!fs::exists(source, ec)) {
        error = "Original recording was moved unexpectedly";
        return false;
    }
    return true;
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
