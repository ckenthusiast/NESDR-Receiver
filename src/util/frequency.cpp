#include "util/frequency.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace nesdr {

std::string formatFrequency(double hz, int precision) {
    std::ostringstream oss;
    oss << std::fixed;
    const double a = std::abs(hz);
    if (a >= 1.0e9) {
        oss << std::setprecision(precision) << (hz / 1.0e9) << " GHz";
    } else if (a >= 1.0e6) {
        oss << std::setprecision(precision) << (hz / 1.0e6) << " MHz";
    } else if (a >= 1.0e3) {
        oss << std::setprecision(std::max(1, precision - 3)) << (hz / 1.0e3) << " kHz";
    } else {
        oss << std::setprecision(1) << hz << " Hz";
    }
    return oss.str();
}

bool parseFrequency(const std::string& text, double unitHz, double& outHz) {
    std::string s;
    s.reserve(text.size());
    for (char c : text) {
        if (!std::isspace(static_cast<unsigned char>(c))) {
            s.push_back(c);
        }
    }
    if (s.empty()) {
        return false;
    }

    double scale = unitHz > 0.0 ? unitHz : 1.0;
    auto lower = s;
    for (char& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (lower.size() >= 3 && lower.substr(lower.size() - 3) == "ghz") {
        scale = 1.0e9;
        s.resize(s.size() - 3);
    } else if (lower.size() >= 3 && lower.substr(lower.size() - 3) == "mhz") {
        scale = 1.0e6;
        s.resize(s.size() - 3);
    } else if (lower.size() >= 3 && lower.substr(lower.size() - 3) == "khz") {
        scale = 1.0e3;
        s.resize(s.size() - 3);
    } else if (!lower.empty() && (lower.back() == 'g' || lower.back() == 'm' || lower.back() == 'k')) {
        const char u = lower.back();
        scale = (u == 'g') ? 1.0e9 : (u == 'm') ? 1.0e6 : 1.0e3;
        s.pop_back();
    } else if (lower.size() >= 2 && lower.substr(lower.size() - 2) == "hz") {
        scale = 1.0;
        s.resize(s.size() - 2);
    }

    try {
        size_t idx = 0;
        const double v = std::stod(s, &idx);
        if (idx != s.size() || !std::isfinite(v)) {
            return false;
        }
        outHz = v * scale;
        return true;
    } catch (...) {
        return false;
    }
}

double clampFrequency(double hz, double minHz, double maxHz) {
    return std::min(maxHz, std::max(minHz, hz));
}

std::string formatBytes(std::uintmax_t bytes) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(1);
    if (bytes >= 1024ull * 1024ull * 1024ull) {
        oss << (bytes / (1024.0 * 1024.0 * 1024.0)) << " GB";
    } else if (bytes >= 1024ull * 1024ull) {
        oss << (bytes / (1024.0 * 1024.0)) << " MB";
    } else if (bytes >= 1024ull) {
        oss << (bytes / 1024.0) << " KB";
    } else {
        oss << bytes << " B";
    }
    return oss.str();
}

std::string formatDuration(double seconds) {
    if (seconds < 0.0) {
        seconds = 0.0;
    }
    const int total = static_cast<int>(seconds);
    const int h = total / 3600;
    const int m = (total % 3600) / 60;
    const int s = total % 60;
    std::ostringstream oss;
    oss << std::setfill('0');
    if (h > 0) {
        oss << h << ":" << std::setw(2) << m << ":" << std::setw(2) << s;
    } else {
        oss << std::setw(2) << m << ":" << std::setw(2) << s;
    }
    return oss.str();
}

}  // namespace nesdr
