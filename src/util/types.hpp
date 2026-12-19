#pragma once

#include <complex>
#include <cstdint>
#include <string>
#include <vector>

namespace nesdr {

using Complex = std::complex<float>;

enum class DemodMode {
    WFM,
    NFM,
    AM,
    USB,
    LSB,
    CW
};

enum class SourceKind {
    Simulated,
    RtlSdr,
    IqFile
};

enum class DirectSampling {
    Disabled = 0,
    IBranch = 1,
    QBranch = 2
};

enum class IqFormat {
    CF32,
    CU8,
    CS16,
    WAV
};

inline const char* demodModeName(DemodMode m) {
    switch (m) {
        case DemodMode::WFM: return "WFM";
        case DemodMode::NFM: return "NFM";
        case DemodMode::AM:  return "AM";
        case DemodMode::USB: return "USB";
        case DemodMode::LSB: return "LSB";
        case DemodMode::CW:  return "CW";
    }
    return "WFM";
}

inline DemodMode demodModeFromName(const std::string& s) {
    if (s == "NFM") return DemodMode::NFM;
    if (s == "AM")  return DemodMode::AM;
    if (s == "USB") return DemodMode::USB;
    if (s == "LSB") return DemodMode::LSB;
    if (s == "CW")  return DemodMode::CW;
    return DemodMode::WFM;
}

inline float defaultBandwidth(DemodMode m) {
    switch (m) {
        case DemodMode::WFM: return 150000.0f;
        case DemodMode::NFM: return 12500.0f;
        case DemodMode::AM:  return 10000.0f;
        case DemodMode::USB: return 2700.0f;
        case DemodMode::LSB: return 2700.0f;
        case DemodMode::CW:  return 500.0f;
    }
    return 12500.0f;
}

struct DeviceInfo {
    int index = -1;
    std::string name;
    std::string manufacturer;
    std::string product;
    std::string serial;
};

}  // namespace nesdr
