#include "radio/ham_bands.hpp"

#include <algorithm>
#include <cmath>

namespace nesdr {
namespace {

HamBand makeHam(std::string id, std::string name, Region region, double start, double end, double defHz,
                DemodMode mode, float bw, double step, DirectSampling ds) {
    HamBand b;
    b.id = std::move(id);
    b.name = std::move(name);
    b.region = region;
    b.startHz = start;
    b.endHz = end;
    b.defaultHz = defHz;
    b.mode = mode;
    b.bandwidthHz = bw;
    b.stepHz = step;
    b.direct = ds;
    return b;
}

DirectSampling samplingForHam(double startHz) {
    return startHz < 24.0e6 ? DirectSampling::QBranch : DirectSampling::Disabled;
}

}  // namespace

const std::vector<HamBand>& allHamBands() {
    static const std::vector<HamBand> kBands = {
        // UK / EU allocations
        makeHam("eu-160m", "160m", Region::UkEu, 1.810e6, 2.000e6, 1.900e6, DemodMode::LSB, 2700.0f, 100.0,
                samplingForHam(1.810e6)),
        makeHam("eu-80m", "80m", Region::UkEu, 3.500e6, 3.800e6, 3.700e6, DemodMode::LSB, 2700.0f, 100.0,
                samplingForHam(3.500e6)),
        makeHam("eu-60m", "60m", Region::UkEu, 5.250e6, 5.450e6, 5.357e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(5.250e6)),
        makeHam("eu-40m", "40m", Region::UkEu, 7.000e6, 7.200e6, 7.100e6, DemodMode::LSB, 2700.0f, 100.0,
                samplingForHam(7.000e6)),
        makeHam("eu-30m", "30m", Region::UkEu, 10.100e6, 10.150e6, 10.136e6, DemodMode::USB, 2700.0f, 50.0,
                samplingForHam(10.100e6)),
        makeHam("eu-20m", "20m", Region::UkEu, 14.000e6, 14.350e6, 14.200e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(14.000e6)),
        makeHam("eu-17m", "17m", Region::UkEu, 18.068e6, 18.168e6, 18.130e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(18.068e6)),
        makeHam("eu-15m", "15m", Region::UkEu, 21.000e6, 21.450e6, 21.200e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(21.000e6)),
        makeHam("eu-12m", "12m", Region::UkEu, 24.890e6, 24.990e6, 24.950e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(24.890e6)),
        makeHam("eu-10m", "10m", Region::UkEu, 28.000e6, 29.700e6, 28.400e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(28.000e6)),
        makeHam("eu-6m", "6m", Region::UkEu, 50.000e6, 52.000e6, 50.150e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(50.000e6)),
        makeHam("eu-4m", "4m", Region::UkEu, 70.000e6, 70.500e6, 70.200e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(70.000e6)),
        makeHam("eu-2m", "2m", Region::UkEu, 144.000e6, 146.000e6, 145.500e6, DemodMode::NFM, 12500.0f, 12500.0,
                samplingForHam(144.000e6)),
        makeHam("eu-70cm", "70cm", Region::UkEu, 430.000e6, 440.000e6, 433.500e6, DemodMode::NFM, 12500.0f, 25000.0,
                samplingForHam(430.000e6)),
        makeHam("eu-23cm", "23cm", Region::UkEu, 1240.000e6, 1300.000e6, 1296.200e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(1240.000e6)),

        // US / NA allocations
        makeHam("us-160m", "160m", Region::UsNa, 1.800e6, 2.000e6, 1.900e6, DemodMode::LSB, 2700.0f, 100.0,
                samplingForHam(1.800e6)),
        makeHam("us-80m", "80m", Region::UsNa, 3.500e6, 4.000e6, 3.850e6, DemodMode::LSB, 2700.0f, 100.0,
                samplingForHam(3.500e6)),
        makeHam("us-60m", "60m", Region::UsNa, 5.330e6, 5.405e6, 5.357e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(5.330e6)),
        makeHam("us-40m", "40m", Region::UsNa, 7.000e6, 7.300e6, 7.200e6, DemodMode::LSB, 2700.0f, 100.0,
                samplingForHam(7.000e6)),
        makeHam("us-30m", "30m", Region::UsNa, 10.100e6, 10.150e6, 10.136e6, DemodMode::USB, 2700.0f, 50.0,
                samplingForHam(10.100e6)),
        makeHam("us-20m", "20m", Region::UsNa, 14.000e6, 14.350e6, 14.250e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(14.000e6)),
        makeHam("us-17m", "17m", Region::UsNa, 18.068e6, 18.168e6, 18.140e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(18.068e6)),
        makeHam("us-15m", "15m", Region::UsNa, 21.000e6, 21.450e6, 21.300e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(21.000e6)),
        makeHam("us-12m", "12m", Region::UsNa, 24.890e6, 24.990e6, 24.950e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(24.890e6)),
        makeHam("us-10m", "10m", Region::UsNa, 28.000e6, 29.700e6, 28.400e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(28.000e6)),
        makeHam("us-6m", "6m", Region::UsNa, 50.000e6, 54.000e6, 50.150e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(50.000e6)),
        makeHam("us-2m", "2m", Region::UsNa, 144.000e6, 148.000e6, 146.520e6, DemodMode::NFM, 12500.0f, 5000.0,
                samplingForHam(144.000e6)),
        makeHam("us-125cm", "1.25m", Region::UsNa, 222.000e6, 225.000e6, 223.500e6, DemodMode::NFM, 12500.0f, 5000.0,
                samplingForHam(222.000e6)),
        makeHam("us-70cm", "70cm", Region::UsNa, 420.000e6, 450.000e6, 446.000e6, DemodMode::NFM, 12500.0f, 25000.0,
                samplingForHam(420.000e6)),
        makeHam("us-33cm", "33cm", Region::UsNa, 902.000e6, 928.000e6, 927.500e6, DemodMode::NFM, 12500.0f, 12500.0,
                samplingForHam(902.000e6)),
        makeHam("us-23cm", "23cm", Region::UsNa, 1240.000e6, 1300.000e6, 1296.200e6, DemodMode::USB, 2700.0f, 100.0,
                samplingForHam(1240.000e6)),
    };
    return kBands;
}

std::vector<HamBand> hamBandsFor(Region region) {
    std::vector<HamBand> out;
    for (const auto& band : allHamBands()) {
        if (region == Region::All || band.region == region) out.push_back(band);
    }
    if (region == Region::All) {
        // Prefer the wider US/NA edges when both regions are shown, and keep UK-only 4m.
        std::vector<HamBand> merged;
        for (const auto& band : out) {
            bool replaced = false;
            for (auto& existing : merged) {
                if (existing.name == band.name) {
                    existing.startHz = std::min(existing.startHz, band.startHz);
                    existing.endHz = std::max(existing.endHz, band.endHz);
                    if (band.region == Region::UsNa) existing.defaultHz = band.defaultHz;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) merged.push_back(band);
        }
        return merged;
    }
    return out;
}

const HamBand* findHamBand(const std::string& id) {
    for (const auto& band : allHamBands()) {
        if (band.id == id) return &band;
    }
    return nullptr;
}

const HamBand* hamBandForFrequency(double hz, Region region) {
    const HamBand* best = nullptr;
    double bestSpan = 1e99;
    for (const auto& band : allHamBands()) {
        if (region != Region::All && band.region != region) continue;
        if (hz + 1.0 >= band.startHz && hz - 1.0 <= band.endHz) {
            const double span = band.endHz - band.startHz;
            if (span < bestSpan) {
                bestSpan = span;
                best = &band;
            }
        }
    }
    return best;
}

bool isHamFrequency(double hz, Region region) {
    return hamBandForFrequency(hz, region) != nullptr;
}

DemodMode defaultHamMode(double hz, Region region) {
    if (const HamBand* band = hamBandForFrequency(hz, region)) return band->mode;
    if (hz < 10.0e6) return DemodMode::LSB;
    if (hz < 30.0e6) return DemodMode::USB;
    if (hz < 54.0e6 || (hz >= 70.0e6 && hz < 71.0e6) || hz >= 1240.0e6) return DemodMode::USB;
    return DemodMode::NFM;
}

}  // namespace nesdr
