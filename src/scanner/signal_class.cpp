#include "scanner/signal_class.hpp"

#include <cmath>
#include <cstdio>

namespace nesdr {

bool isHfFrequency(double hz) { return hz >= 100.0e3 && hz < 24.0e6; }

DirectSampling samplingForFrequency(double hz) {
    return isHfFrequency(hz) ? DirectSampling::QBranch : DirectSampling::Disabled;
}

std::string wavelengthLabel(double hz) {
    if (hz <= 0.0) return {};
    const double metres = 299792458.0 / hz;
    char buf[48];
    if (hz >= 1087.0e6 && hz <= 1093.0e6) return "27cm ADS-B";
    if (hz >= 87.5e6 && hz <= 108.0e6) {
        std::snprintf(buf, sizeof(buf), "%.0fm FM", metres);
        return buf;
    }
    if (hz < 300.0e3) return "LW";
    if (hz < 3.0e6 && hz >= 530.0e3) return "MW";
    if (hz >= 1.8e6 && hz < 2.0e6) return "160m HF";
    if (hz >= 3.5e6 && hz < 4.0e6) return "80m HF";
    if (hz >= 7.0e6 && hz < 7.3e6) return "40m HF";
    if (hz >= 10.1e6 && hz < 10.15e6) return "30m HF";
    if (hz >= 14.0e6 && hz < 14.35e6) return "20m HF";
    if (hz >= 18.068e6 && hz < 18.168e6) return "17m HF";
    if (hz >= 21.0e6 && hz < 21.45e6) return "15m HF";
    if (hz >= 24.89e6 && hz < 24.99e6) return "12m HF";
    if (hz >= 28.0e6 && hz < 29.7e6) return "10m HF";
    if (hz >= 144.0e6 && hz < 148.0e6) return "2m";
    if (hz >= 420.0e6 && hz <= 450.0e6) return "70cm";
    if (hz >= 430.0e6 && hz < 440.0e6) return "70cm";
    if (metres >= 9.5) {
        std::snprintf(buf, sizeof(buf), "%.0fm HF", metres);
        return buf;
    }
    if (metres >= 1.0) {
        std::snprintf(buf, sizeof(buf), "%.1fm", metres);
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%.0fcm", metres * 100.0);
    return buf;
}

static bool nearHz(double hz, double target, double tol) { return std::fabs(hz - target) <= tol; }

std::string contentCategory(double hz, DemodMode mode, const std::string& bandName, const std::string& decoded) {
    const std::string d = decoded;
    if (d.find("ADS-B") != std::string::npos || nearHz(hz, 1090.0e6, 1.5e6)) return "ADS-B Aircraft";
    if (d.find("APRS") != std::string::npos || (d.find(">") != std::string::npos && d.find(":") != std::string::npos))
        return "APRS / Packet";
    if (nearHz(hz, 144.800e6, 8000.0) || nearHz(hz, 144.390e6, 8000.0)) return "APRS / Packet";
    if (d.find("POCSAG") != std::string::npos || d.find("PAGER") != std::string::npos) return "POCSAG Pager";
    if (nearHz(hz, 153.350e6, 12000.0) || nearHz(hz, 466.075e6, 12000.0) || nearHz(hz, 929.612e6, 15000.0))
        return "POCSAG Pager";
    if (mode == DemodMode::CW || bandName.find("CW") != std::string::npos) return "Morse / CW";
    if (nearHz(hz, 14.060e6, 4000.0) || nearHz(hz, 7.030e6, 4000.0)) return "Morse / CW";
    if (nearHz(hz, 14.085e6, 4000.0) || bandName.find("RTTY") != std::string::npos) return "RTTY / Digital";
    if (mode == DemodMode::WFM || (hz >= 87.5e6 && hz <= 108.0e6)) return "Broadcast FM";
    if (bandName.find("Air") != std::string::npos || (hz >= 118.0e6 && hz <= 137.0e6)) return "Aviation";
    if (bandName.find("Marine") != std::string::npos || (hz >= 156.0e6 && hz <= 162.0e6)) return "Marine";
    if (bandName.find("Weather") != std::string::npos || bandName.find("NOAA") != std::string::npos ||
        (hz >= 162.4e6 && hz <= 162.55e6))
        return "Weather";
    if (bandName.find("ISM") != std::string::npos || nearHz(hz, 433.92e6, 0.4e6) || nearHz(hz, 868.3e6, 0.6e6) ||
        nearHz(hz, 915.0e6, 1.0e6))
        return "ISM / Telemetry";
    if (mode == DemodMode::NFM || mode == DemodMode::AM || mode == DemodMode::USB || mode == DemodMode::LSB)
        return "Voice";
    return "Unknown";
}

std::string sUnitLabel(float dbfs) {
    const float s = 9.0f + (dbfs + 73.0f) / 6.0f;
    char buf[24];
    if (s < 9.5f) {
        int n = static_cast<int>(std::lround(s));
        if (n < 1) n = 1;
        if (n > 9) n = 9;
        std::snprintf(buf, sizeof(buf), "S%d", n);
    } else {
        const float over = std::min(40.0f, (s - 9.0f) * 6.0f);
        std::snprintf(buf, sizeof(buf), "S9+%.0f", over);
    }
    return buf;
}

std::string matchChannelName(double hz, Region region) {
    const StandardChannel* best = nullptr;
    double bestErr = 1.0e12;
    for (const auto& ch : standardChannelsFor(region)) {
        const double err = std::fabs(ch.frequencyHz - hz);
        if (err < bestErr) {
            bestErr = err;
            best = &ch;
        }
    }
    if (!best) return {};
    const double tol = best->mode == DemodMode::WFM ? 40000.0 : 4000.0;
    if (bestErr > tol) return {};
    return best->name.empty() ? best->label : best->name;
}

}  // namespace nesdr
