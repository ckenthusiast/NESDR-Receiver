#include "radio/cb_channels.hpp"

#include <cmath>

namespace nesdr {
namespace {

// CEPT / US 40-channel CB. Channels 23-25 are not in strict numeric order.
constexpr double kCeptHz[40] = {
    26.965e6, 26.975e6, 26.985e6, 27.005e6, 27.015e6, 27.025e6, 27.035e6, 27.055e6, 27.065e6, 27.075e6,
    27.085e6, 27.105e6, 27.115e6, 27.125e6, 27.135e6, 27.155e6, 27.165e6, 27.175e6, 27.185e6, 27.205e6,
    27.215e6, 27.225e6, 27.255e6, 27.235e6, 27.245e6, 27.265e6, 27.275e6, 27.285e6, 27.295e6, 27.305e6,
    27.315e6, 27.325e6, 27.335e6, 27.345e6, 27.355e6, 27.365e6, 27.375e6, 27.385e6, 27.395e6, 27.405e6,
};

std::string noteForChannel(int number) {
    if (number == 9) return "Emergency";
    if (number == 19) return "Highway";
    return {};
}

}  // namespace

const char* cbPlanId(CbPlan plan) {
    return plan == CbPlan::Uk81 ? "uk81" : "cept";
}

const char* cbPlanLabel(CbPlan plan, Region region) {
    if (plan == CbPlan::Uk81) return "UK 27/81";
    if (region == Region::UsNa) return "US 40-channel";
    return "CEPT / EU 40";
}

CbPlan cbPlanFromId(const std::string& id, Region region) {
    if (id == "uk81" || id == "UK 27/81") {
        if (region == Region::UsNa) return CbPlan::Cept;
        return CbPlan::Uk81;
    }
    return CbPlan::Cept;
}

std::vector<CbPlan> cbPlansFor(Region region) {
    if (region == Region::UsNa) return {CbPlan::Cept};
    return {CbPlan::Cept, CbPlan::Uk81};
}

CbPlan defaultCbPlan(Region region) {
    (void)region;
    return CbPlan::Cept;
}

std::vector<CbChannel> cbChannels(CbPlan plan) {
    std::vector<CbChannel> out;
    out.reserve(40);
    for (int n = 1; n <= 40; ++n) {
        CbChannel ch;
        ch.number = n;
        ch.note = noteForChannel(n);
        if (plan == CbPlan::Uk81) ch.frequencyHz = 27.60125e6 + (n - 1) * 10.0e3;
        else ch.frequencyHz = kCeptHz[n - 1];
        out.push_back(std::move(ch));
    }
    return out;
}

const CbChannel* findCbChannel(const std::vector<CbChannel>& channels, int number) {
    for (const auto& ch : channels) {
        if (ch.number == number) return &ch;
    }
    return nullptr;
}

const CbChannel* cbChannelForFrequency(const std::vector<CbChannel>& channels, double hz, double toleranceHz) {
    const CbChannel* best = nullptr;
    double bestErr = toleranceHz;
    for (const auto& ch : channels) {
        const double err = std::fabs(ch.frequencyHz - hz);
        if (err <= bestErr) {
            bestErr = err;
            best = &ch;
        }
    }
    return best;
}

DemodMode defaultCbMode(Region region) {
    return region == Region::UsNa ? DemodMode::AM : DemodMode::NFM;
}

float defaultCbBandwidth(DemodMode mode, Region region) {
    if (mode == DemodMode::USB || mode == DemodMode::LSB) return 2700.0f;
    if (mode == DemodMode::AM) return region == Region::UsNa ? 6000.0f : 8000.0f;
    return 10000.0f;
}

bool cbModeAllowed(DemodMode mode) {
    return mode == DemodMode::AM || mode == DemodMode::NFM || mode == DemodMode::USB || mode == DemodMode::LSB;
}

const char* cbModeLabel(DemodMode mode) {
    if (mode == DemodMode::NFM) return "FM";
    return demodModeName(mode);
}

DemodMode cbModeFromLabel(const std::string& label) {
    if (label == "FM" || label == "NFM") return DemodMode::NFM;
    if (label == "USB") return DemodMode::USB;
    if (label == "LSB") return DemodMode::LSB;
    return DemodMode::AM;
}

}  // namespace nesdr
