#include "radio/band_plan.hpp"

#include <algorithm>
#include <cmath>

namespace nesdr {

static BandPlan makeBand(std::string id, std::string name, Region region, double start, double end,
                         double step, DemodMode mode, float bw, float deemph, DirectSampling ds,
                         bool fmGrid = false, double origin = 0.0) {
    BandPlan b;
    b.id = std::move(id);
    b.name = std::move(name);
    b.region = region;
    b.startHz = start;
    b.endHz = end;
    b.stepHz = step;
    b.mode = mode;
    b.bandwidthHz = bw;
    b.deemphasisUs = deemph;
    b.direct = ds;
    b.fmGrid = fmGrid;
    b.fmGridOriginHz = origin;
    return b;
}

const std::vector<BandPlan>& allBandPlans() {
    static const std::vector<BandPlan> kBands = {
        makeBand("eu-fm", "FM Broadcast", Region::UkEu, 87.5e6, 108.0e6, 100e3, DemodMode::WFM, 150000.0f,
                 50.0f, DirectSampling::Disabled, true, 87.5e6),
        makeBand("eu-lw", "Long Wave", Region::All, 148.0e3, 283.0e3, 9e3, DemodMode::AM, 6000.0f, 50.0f,
                 DirectSampling::QBranch),
        makeBand("eu-mw", "Medium Wave", Region::UkEu, 531.0e3, 1602.0e3, 9e3, DemodMode::AM, 9000.0f, 50.0f,
                 DirectSampling::QBranch),
        makeBand("eu-sw", "Shortwave", Region::UkEu, 2.3e6, 26.1e6, 5e3, DemodMode::AM, 10000.0f, 50.0f,
                 DirectSampling::QBranch),
        makeBand("eu-pmr", "PMR446", Region::UkEu, 446.00625e6, 446.19375e6, 12.5e3, DemodMode::NFM, 12500.0f,
                 50.0f, DirectSampling::Disabled),
        makeBand("eu-cb", "UK CB", Region::UkEu, 27.60125e6, 27.99125e6, 10e3, DemodMode::NFM, 10000.0f, 50.0f,
                 DirectSampling::Disabled),
        makeBand("eu-air", "Airband", Region::UkEu, 118.0e6, 137.0e6, 8.33e3, DemodMode::AM, 8330.0f, 50.0f,
                 DirectSampling::Disabled),
        makeBand("eu-marine", "Marine VHF", Region::UkEu, 156.0e6, 163.0e6, 25e3, DemodMode::NFM, 12500.0f,
                 50.0f, DirectSampling::Disabled),
        makeBand("eu-2m", "2m Amateur", Region::UkEu, 144.0e6, 146.0e6, 12.5e3, DemodMode::NFM, 12500.0f, 50.0f,
                 DirectSampling::Disabled),
        makeBand("eu-70cm", "70cm Amateur", Region::UkEu, 430.0e6, 440.0e6, 25e3, DemodMode::NFM, 12500.0f,
                 50.0f, DirectSampling::Disabled),
        makeBand("eu-hf", "HF Shortwave", Region::UkEu, 3.0e6, 24.0e6, 5e3, DemodMode::AM, 6000.0f, 50.0f,
                 DirectSampling::QBranch),

        makeBand("us-fm", "FM Broadcast", Region::UsNa, 87.9e6, 107.9e6, 200e3, DemodMode::WFM, 150000.0f,
                 75.0f, DirectSampling::Disabled, true, 87.9e6),
        makeBand("us-mw", "Medium Wave", Region::UsNa, 530.0e3, 1700.0e3, 10e3, DemodMode::AM, 10000.0f, 75.0f,
                 DirectSampling::QBranch),
        makeBand("us-sw", "Shortwave", Region::UsNa, 2.3e6, 26.1e6, 5e3, DemodMode::AM, 10000.0f, 75.0f,
                 DirectSampling::QBranch),
        makeBand("us-frs", "FRS / GMRS", Region::UsNa, 462.5625e6, 467.7125e6, 12.5e3, DemodMode::NFM, 12500.0f,
                 75.0f, DirectSampling::Disabled),
        makeBand("us-noaa", "NOAA Weather", Region::UsNa, 162.400e6, 162.550e6, 25e3, DemodMode::NFM, 12500.0f,
                 75.0f, DirectSampling::Disabled),
        makeBand("us-cb", "US CB", Region::UsNa, 26.965e6, 27.405e6, 10e3, DemodMode::AM, 6000.0f, 75.0f,
                 DirectSampling::Disabled),
        makeBand("us-air", "Airband", Region::UsNa, 118.0e6, 137.0e6, 25e3, DemodMode::AM, 10000.0f, 75.0f,
                 DirectSampling::Disabled),
        makeBand("us-marine", "Marine VHF", Region::UsNa, 156.0e6, 163.0e6, 25e3, DemodMode::NFM, 12500.0f,
                 75.0f, DirectSampling::Disabled),
        makeBand("us-2m", "2m Amateur", Region::UsNa, 144.0e6, 148.0e6, 5e3, DemodMode::NFM, 12500.0f, 75.0f,
                 DirectSampling::Disabled),
        makeBand("us-70cm", "70cm Amateur", Region::UsNa, 420.0e6, 450.0e6, 25e3, DemodMode::NFM, 12500.0f,
                 75.0f, DirectSampling::Disabled),
        makeBand("us-hf", "HF Shortwave", Region::UsNa, 3.0e6, 24.0e6, 5e3, DemodMode::AM, 6000.0f, 75.0f,
                 DirectSampling::QBranch),
    };
    return kBands;
}

std::vector<BandPlan> bandPlansFor(Region region) {
    std::vector<BandPlan> out;
    for (const auto& b : allBandPlans()) {
        if (region == Region::All || b.region == region) {
            out.push_back(b);
        }
    }
    return out;
}

const BandPlan* findBandPlan(const std::string& id) {
    for (const auto& b : allBandPlans()) {
        if (b.id == id) return &b;
    }
    return nullptr;
}

const BandPlan* bandForFrequency(double hz, Region region) {
    const BandPlan* best = nullptr;
    double bestSpan = 1e99;
    for (const auto& b : allBandPlans()) {
        if (region != Region::All && b.region != region) continue;
        if (hz + 1.0 >= b.startHz && hz - 1.0 <= b.endHz) {
            const double span = b.endHz - b.startHz;
            if (span < bestSpan) {
                bestSpan = span;
                best = &b;
            }
        }
    }
    return best;
}

static StandardChannel ch(std::string id, std::string label, std::string name, std::string group, Region region,
                          double hz, DemodMode mode, float bw) {
    return StandardChannel{std::move(id), std::move(label), std::move(name), std::move(group),
                           region, hz, mode, bw};
}

const std::vector<StandardChannel>& allStandardChannels() {
    static std::vector<StandardChannel> kChannels = [] {
        std::vector<StandardChannel> v;
        for (int i = 1; i <= 16; ++i) {
            const double hz = 446.00625e6 + (i - 1) * 12.5e3;
            v.push_back(ch("pmr-" + std::to_string(i), "PMR Ch " + std::to_string(i),
                           "PMR446 Channel " + std::to_string(i), "PMR446", Region::UkEu, hz, DemodMode::NFM,
                           12500.0f));
        }
        const double frs[] = {462.5625e6, 462.5875e6, 462.6125e6, 462.6375e6, 462.6625e6, 462.6875e6,
                              462.7125e6, 467.5625e6, 467.5875e6, 467.6125e6, 467.6375e6, 467.6625e6,
                              467.6875e6, 467.7125e6, 462.5500e6, 462.5750e6, 462.6000e6, 462.6250e6,
                              462.6500e6, 462.6750e6, 462.7000e6, 462.7250e6};
        for (int i = 0; i < 22; ++i) {
            v.push_back(ch("frs-" + std::to_string(i + 1), "FRS Ch " + std::to_string(i + 1),
                           "FRS/GMRS Channel " + std::to_string(i + 1), "FRS/GMRS", Region::UsNa, frs[i],
                           DemodMode::NFM, 12500.0f));
        }
        const double noaa[] = {162.400e6, 162.425e6, 162.450e6, 162.475e6, 162.500e6, 162.525e6, 162.550e6};
        for (int i = 0; i < 7; ++i) {
            v.push_back(ch("wx-" + std::to_string(i + 1), "WX" + std::to_string(i + 1),
                           "NOAA Weather " + std::to_string(i + 1), "NOAA", Region::UsNa, noaa[i],
                           DemodMode::NFM, 12500.0f));
        }
        struct Marine { const char* label; const char* name; double hz; };
        const Marine marine[] = {
            {"CH 16", "Marine Distress", 156.800e6},
            {"CH 06", "Intership", 156.300e6},
            {"CH 13", "Bridge to Bridge", 156.650e6},
            {"CH 70", "DSC", 156.525e6},
            {"CH 67", "Marine Ch 67", 156.375e6},
            {"CH 68", "Marine Ch 68", 156.425e6},
            {"CH 72", "Marine Ch 72", 156.625e6},
        };
        for (const auto& m : marine) {
            v.push_back(ch(std::string("marine-") + m.label, m.label, m.name, "Marine VHF", Region::All, m.hz,
                           DemodMode::NFM, 12500.0f));
        }
        v.push_back(ch("air-guard", "Guard", "Airband Guard", "Airband", Region::All, 121.500e6, DemodMode::AM,
                       10000.0f));
        v.push_back(ch("iss", "ISS", "ISS Voice Downlink", "Amateur", Region::All, 145.800e6, DemodMode::NFM,
                       12500.0f));
        return v;
    }();
    return kChannels;
}

std::vector<StandardChannel> standardChannelsFor(Region region) {
    std::vector<StandardChannel> out;
    for (const auto& c : allStandardChannels()) {
        if (region == Region::All || c.region == Region::All || c.region == region) {
            out.push_back(c);
        }
    }
    return out;
}

double snapToBandGrid(const BandPlan& band, double hz) {
    if (band.fmGrid && band.stepHz > 0.0) {
        const double origin = band.fmGridOriginHz > 0.0 ? band.fmGridOriginHz : band.startHz;
        const double n = std::round((hz - origin) / band.stepHz);
        return std::clamp(origin + n * band.stepHz, band.startHz, band.endHz);
    }
    if (band.stepHz <= 0.0) return hz;
    const double n = std::round((hz - band.startHz) / band.stepHz);
    return std::clamp(band.startHz + n * band.stepHz, band.startHz, band.endHz);
}

double snapFrequency(double hz, Region region) {
    if (const BandPlan* b = bandForFrequency(hz, region)) {
        return snapToBandGrid(*b, hz);
    }
    return hz;
}

float defaultDeemphasisUs(Region region) {
    return region == Region::UsNa ? 75.0f : 50.0f;
}

}  // namespace nesdr
