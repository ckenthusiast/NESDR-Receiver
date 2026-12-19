#include "scanner/band_presets.hpp"

namespace nesdr {

const std::vector<BandPreset>& bandPresets() {
    static const std::vector<BandPreset> kPresets = {
        {"FM Broadcast", 88.0e6, 108.0e6, 100.0e3, DemodMode::WFM, DirectSampling::Disabled},
        {"Airband", 118.0e6, 137.0e6, 25.0e3, DemodMode::AM, DirectSampling::Disabled},
        {"Marine VHF", 156.0e6, 163.0e6, 25.0e3, DemodMode::NFM, DirectSampling::Disabled},
        {"2m Amateur", 144.0e6, 148.0e6, 12.5e3, DemodMode::NFM, DirectSampling::Disabled},
        {"70cm Amateur", 430.0e6, 440.0e6, 25.0e3, DemodMode::NFM, DirectSampling::Disabled},
        {"PMR446", 446.0e6, 446.2e6, 6.25e3, DemodMode::NFM, DirectSampling::Disabled},
        {"NOAA Weather", 162.4e6, 162.55e6, 25.0e3, DemodMode::NFM, DirectSampling::Disabled},
        {"HF Shortwave (Q-branch)", 2.3e6, 21.85e6, 5.0e3, DemodMode::AM, DirectSampling::QBranch},
    };
    return kPresets;
}

}  // namespace nesdr
