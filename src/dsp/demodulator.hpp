#pragma once

#include "dsp/cleanup.hpp"
#include "dsp/filters.hpp"
#include "util/types.hpp"

#include <vector>

namespace nesdr {

struct DemodConfig {
    DemodMode mode = DemodMode::WFM;
    float bandwidthHz = 150000.0f;
    float deemphasisUs = 75.0f;
    bool agc = true;
    bool squelchEnabled = true;
    float squelchDb = -55.0f;
    float volume = 0.7f;
    bool mute = false;
    float cwBfoHz = 700.0f;
    float agcSpeed = 0.5f;
};

class Demodulator {
public:
    static constexpr double kAudioRate = 48000.0;

    void configure(double inputRate, const DemodConfig& cfg);
    void setVfoOffset(double offsetHz);
    void setConfig(const DemodConfig& cfg);
    const DemodConfig& config() const { return cfg_; }

    // Process IQ at the configured input rate. Writes mono audio at 48 kHz.
    // Returns number of audio samples produced.
    size_t process(const Complex* iq, size_t n, float* audioOut, size_t audioCap);

    float signalDb() const { return signalDb_; }
    bool squelchOpen() const { return clean_.softSquelch && clean_.autoClean ? softSql_.open() : squelch_.open(); }
    double ifRate() const { return ifRate_; }
    const std::vector<float>& mpx() const { return mpx_; }
    // Demodulated audio before hi-cut, noise reduction, AGC and squelch, for decoders.
    const std::vector<float>& decoderAudio() const { return decoderAudio_; }

    void setClean(const CleanConfig& cfg);
    const CleanConfig& clean() const { return clean_; }
    CleanStatus cleanStatus() const { return cleanStatus_; }
    void setMeasuredSnr(float snrDb) { snrDb_ = snrDb; }

private:
    void rebuild();
    float demodSample(Complex x);

    DemodConfig cfg_{};
    double inputRate_ = 2.4e6;
    double ifRate_ = 48000.0;
    double vfoOffset_ = 0.0;

    Nco nco_;
    ComplexDecimator decim_;
    ComplexFirFilter channel_;
    DcBlocker dc_;
    Deemphasis deemph_;
    AudioAgc agc_;
    Squelch squelch_;
    FractionalResampler resampler_;

    Complex fmPrev_{1.0f, 0.0f};
    float signalDb_ = -120.0f;
    float signalSmooth_ = -120.0f;

    std::vector<Complex> mixed_;
    std::vector<Complex> decimated_;
    std::vector<Complex> filtered_;
    std::vector<float> demod_;
    std::vector<float> mpx_;
    std::vector<float> resampled_;
    std::vector<float> decoderAudio_;

    CleanConfig clean_{};
    CleanStatus cleanStatus_{};
    IqNoiseBlanker blanker_;
    FirFilter mpxLpf_;
    AdaptiveHiCut hiCut_;
    AudioNoiseReducer nr_;
    SoftSquelch softSql_;
    float snrDb_ = 20.0f;
    std::vector<Complex> blanked_;
};

}  // namespace nesdr
