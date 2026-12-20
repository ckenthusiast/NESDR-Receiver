#include "util/recording_name.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace nesdr {

std::string sanitizeStationName(const std::string& name) {
    std::string out;
    for (unsigned char c : name) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            out.push_back(static_cast<char>(c));
        } else if (c == ' ' || c == '-' || c == '_') {
            if (!out.empty() && out.back() != '_') out.push_back('_');
        }
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.size() > 32) out.resize(32);
    return out;
}

std::string recordingBaseName(double freqHz, DemodMode mode, const std::string& stationName) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char stamp[40];
    std::snprintf(stamp, sizeof(stamp), "%04d-%02d-%02d_%02d-%02d-%02d", tm.tm_year + 1900, tm.tm_mon + 1,
                  tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
    char freq[32];
    std::snprintf(freq, sizeof(freq), "%.3fMHz", freqHz / 1e6);
    std::string base = std::string(stamp) + "_" + freq + "_" + demodModeName(mode);
    const std::string station = sanitizeStationName(stationName);
    if (!station.empty()) {
        base += "_";
        base += station;
    }
    return base;
}

std::string defaultRecordingsDir() {
#ifdef _WIN32
    const char* profile = std::getenv("USERPROFILE");
    std::filesystem::path base = profile && *profile ? std::filesystem::path(profile) : std::filesystem::path(".");
    return (base / "Documents" / "nesdr-smart-v5" / "Recordings").string();
#else
    const char* home = std::getenv("HOME");
    std::filesystem::path base = home && *home ? std::filesystem::path(home) : std::filesystem::path(".");
    return (base / "Recordings" / "nesdr-smart-v5").string();
#endif
}

}  // namespace nesdr
