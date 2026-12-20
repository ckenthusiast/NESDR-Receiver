#include "scanner/band_sweep.hpp"

#include "scanner/signal_class.hpp"

namespace nesdr {
namespace {

SweepBand band(std::string id, std::string name, double start, double end, double step, DemodMode mode, float bw,
               float deemph, double rate = 2.4e6) {
    SweepBand b;
    b.id = std::move(id);
    b.name = std::move(name);
    b.startHz = start;
    b.endHz = end;
    b.stepHz = step;
    b.mode = mode;
    b.bandwidthHz = bw;
    b.deemphasisUs = deemph;
    b.direct = samplingForFrequency(0.5 * (start + end));
    b.sampleRate = rate;
    return b;
}

void addCommonHf(std::vector<SweepBand>& out, float deemph) {
    out.push_back(band("lw", "Longwave", 153e3, 279e3, 9e3, DemodMode::AM, 6000.0f, deemph));
    out.push_back(band("mw", "Mediumwave", 531e3, 1602e3, 9e3, DemodMode::AM, 6000.0f, deemph));
    out.push_back(band("160m", "160m HF", 1.81e6, 2.00e6, 1e3, DemodMode::LSB, 2700.0f, deemph));
    out.push_back(band("80m", "80m HF", 3.5e6, 3.8e6, 1e3, DemodMode::LSB, 2700.0f, deemph));
    out.push_back(band("40m", "40m HF", 7.0e6, 7.2e6, 500.0, DemodMode::CW, 1800.0f, deemph));
    out.push_back(band("sw", "HF Shortwave", 5.9e6, 6.2e6, 5e3, DemodMode::AM, 6000.0f, deemph));
    out.push_back(band("20m", "20m HF", 14.0e6, 14.35e6, 500.0, DemodMode::USB, 2700.0f, deemph));
    out.push_back(band("15m", "15m HF", 21.0e6, 21.45e6, 1e3, DemodMode::USB, 2700.0f, deemph));
    out.push_back(band("10m", "10m HF", 28.0e6, 28.5e6, 1e3, DemodMode::USB, 2700.0f, deemph));
}

}  // namespace

double sweepHopHz(double sampleRate) { return sampleRate * 0.70; }

std::vector<SweepBand> sweepBandsFor(Region region) {
    std::vector<SweepBand> out;
    const float eu = 50.0f;
    const float us = 75.0f;
    if (region == Region::UkEu || region == Region::All) {
        addCommonHf(out, eu);
        out.push_back(band("eu-fm", "FM Broadcast", 87.5e6, 108.0e6, 100e3, DemodMode::WFM, 180000.0f, eu));
        out.push_back(band("eu-air", "Airband", 118.0e6, 137.0e6, 25e3, DemodMode::AM, 8330.0f, eu));
        out.push_back(band("eu-2m", "2m Amateur", 144.0e6, 146.0e6, 12.5e3, DemodMode::NFM, 12500.0f, eu));
        out.push_back(band("eu-pocsag", "POCSAG Pager", 153.025e6, 153.475e6, 25e3, DemodMode::NFM, 12500.0f, eu));
        out.push_back(band("eu-marine", "Marine VHF", 156.0e6, 162.025e6, 25e3, DemodMode::NFM, 12500.0f, eu));
        out.push_back(band("eu-70", "70cm Amateur", 430.0e6, 440.0e6, 25e3, DemodMode::NFM, 12500.0f, eu));
        out.push_back(band("eu-ism433", "ISM 433 MHz", 433.05e6, 434.79e6, 25e3, DemodMode::NFM, 12500.0f, eu));
        out.push_back(band("eu-pmr", "PMR446", 446.0e6, 446.2e6, 12.5e3, DemodMode::NFM, 12500.0f, eu));
        out.push_back(band("eu-ism868", "ISM 868 MHz", 868.0e6, 868.6e6, 25e3, DemodMode::NFM, 20000.0f, eu));
        out.push_back(band("adsb", "ADS-B 1090", 1089.0e6, 1091.0e6, 1e6, DemodMode::AM, 2.0e6f, eu, 2.048e6));
    }
    if (region == Region::UsNa || region == Region::All) {
        if (region == Region::UsNa) addCommonHf(out, us);
        out.push_back(band("us-fm", "FM Broadcast", 87.9e6, 107.9e6, 200e3, DemodMode::WFM, 180000.0f, us));
        out.push_back(band("us-air", "Airband", 118.0e6, 137.0e6, 25e3, DemodMode::AM, 10000.0f, us));
        out.push_back(band("us-2m", "2m Amateur", 144.0e6, 148.0e6, 5e3, DemodMode::NFM, 12500.0f, us));
        out.push_back(band("us-marine", "Marine VHF", 156.0e6, 162.025e6, 25e3, DemodMode::NFM, 12500.0f, us));
        out.push_back(band("us-noaa", "NOAA Weather", 162.4e6, 162.55e6, 25e3, DemodMode::NFM, 12500.0f, us));
        out.push_back(band("us-70", "70cm Amateur", 420.0e6, 450.0e6, 25e3, DemodMode::NFM, 12500.0f, us));
        out.push_back(band("us-frs", "FRS / GMRS", 462.5625e6, 467.7125e6, 12.5e3, DemodMode::NFM, 12500.0f, us));
        out.push_back(band("us-ism915", "ISM 915 MHz", 902.0e6, 928.0e6, 100e3, DemodMode::NFM, 20000.0f, us));
        out.push_back(band("us-pocsag", "POCSAG Pager", 929.0e6, 932.0e6, 25e3, DemodMode::NFM, 12500.0f, us));
        if (region == Region::UsNa) {
            out.push_back(band("adsb", "ADS-B 1090", 1089.0e6, 1091.0e6, 1e6, DemodMode::AM, 2.0e6f, us, 2.048e6));
        }
    }
    return out;
}

SweepBand fullSpectrumBand(Region region) {
    const float deemph = region == Region::UsNa ? 75.0f : 50.0f;
    return band("full", "Full Spectrum", 100.0e3, 1766.0e6, 25e3, DemodMode::AM, 10000.0f, deemph);
}

std::vector<HuntTarget> digitalHuntTargets(Region region) {
    std::vector<HuntTarget> out;
    auto add = [&](std::string name, double hz, DemodMode mode, float bw, double dwell, double rate = 2.4e6) {
        HuntTarget t;
        t.name = std::move(name);
        t.frequencyHz = hz;
        t.mode = mode;
        t.bandwidthHz = bw;
        t.direct = samplingForFrequency(hz);
        t.sampleRate = rate;
        t.dwellSec = dwell;
        out.push_back(t);
    };
    add("FM RDS", 100.2e6, DemodMode::WFM, 180000.0f, 4.0);
    add("CW 40m", 7.030e6, DemodMode::CW, 1800.0f, 6.0);
    add("CW 20m", 14.060e6, DemodMode::CW, 1800.0f, 6.0);
    add("RTTY 20m", 14.085e6, DemodMode::USB, 2700.0f, 3.6);
    if (region != Region::UsNa) add("APRS EU", 144.800e6, DemodMode::NFM, 12500.0f, 2.6);
    if (region != Region::UkEu) add("APRS US", 144.390e6, DemodMode::NFM, 12500.0f, 2.6);
    if (region != Region::UsNa) {
        add("POCSAG 153.350", 153.350e6, DemodMode::NFM, 12500.0f, 3.0);
        add("POCSAG 466.075", 466.075e6, DemodMode::NFM, 12500.0f, 2.8);
    }
    if (region != Region::UkEu) add("POCSAG 929.612", 929.612e6, DemodMode::NFM, 12500.0f, 2.8);
    add("ADS-B", 1090.0e6, DemodMode::AM, 2.0e6f, 3.0, 2.048e6);
    return out;
}

}  // namespace nesdr
