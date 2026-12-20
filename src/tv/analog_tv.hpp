#pragma once

#include "util/ring_buffer.hpp"
#include "util/types.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nesdr {

class RadioEngine;

enum class AnalogStandard { Pal, Ntsc };

enum class TvSoundCarrier { Off, Uk6, Eu55, Us45 };

struct AnalogPreset {
    const char* name;
    double visionHz;
    const char* group;
};

struct AnalogTvControls {
    AnalogStandard standard = AnalogStandard::Pal;
    float hHold = 1.0f;
    float vHold = 1.0f;
    float contrast = 1.0f;
    float brightness = 0.0f;
    bool invert = false;
    bool autoGain = true;
    TvSoundCarrier sound = TvSoundCarrier::Off;
};

struct AnalogScanHit {
    std::string name;
    double visionHz = 0.0;
    float syncScore = 0.0f;
};

const std::vector<AnalogPreset>& analogTvPresets();

// Builds a synthetic PAL composite IQ block: sync tips plus a greyscale
// bar / crosshatch picture. Used by Simulated SDR and unit tests.
void synthesizePalIq(std::vector<Complex>& out, double sampleRate, int lines, float phase, int startLine = 0);

class AnalogTvDecoder {
public:
    void configure(double sampleRate, const AnalogTvControls& controls);
    void reset();
    // Consumes IQ and returns true when a new raster is complete.
    bool process(const Complex* iq, size_t n);
    bool locked() const { return locked_; }
    int width() const { return width_; }
    int height() const { return height_; }
    const std::vector<uint8_t>& rgb() const { return rgb_; }
    const std::vector<float>& audio() const { return audio_; }

private:
    float sampleLevel(Complex x) const;
    void finishLine();
    void finishFrame();

    double sampleRate_ = 2.4e6;
    AnalogTvControls controls_{};
    int width_ = 320;
    int height_ = 288;
    double samplesPerLine_ = 153.6;
    std::vector<float> line_;
    std::vector<uint8_t> rgb_;
    std::vector<float> audio_;
    std::vector<float> envelope_;
    double linePhase_ = 0.0;
    int lineIndex_ = 0;
    int syncRun_ = 0;
    int vsyncLines_ = 0;
    bool inSync_ = false;
    bool locked_ = false;
    int lockedLines_ = 0;
    float gain_ = 1.0f;
    float dc_ = 0.0f;
    float soundPhase_ = 0.0f;
    float soundPrev_ = 0.0f;
    double audioAcc_ = 0.0;
};

class AnalogTvEngine {
public:
    AnalogTvEngine();
    ~AnalogTvEngine();

    void attach(RadioEngine* radio) { radio_ = radio; }
    bool enter();
    void leave();
    bool active() const { return active_.load(); }
    bool simulated() const { return simulated_; }

    void setControls(const AnalogTvControls& controls);
    AnalogTvControls controls() const;
    void tune(double visionHz);
    double visionHz() const { return visionHz_; }

    void startScan();
    void stopScan();
    void tick();

    bool copyFrame(std::vector<uint8_t>& rgb, int& width, int& height);
    bool locked() const { return locked_.load(); }
    float syncScore() const { return syncScore_.load(); }
    std::vector<AnalogScanHit> scanHits() const;
    bool scanning() const { return scanning_.load(); }
    float scanProgress() const { return scanProgress_.load(); }
    std::string message() const;

    size_t pullAudio(float* out, size_t n);
    void setVolume(float volume, bool mute);

private:
    void worker();

    RadioEngine* radio_ = nullptr;
    std::atomic<bool> active_{false};
    std::atomic<bool> stop_{false};
    bool simulated_ = true;
    std::thread worker_;
    mutable std::mutex mu_;
    AnalogTvControls controls_{};
    AnalogTvDecoder decoder_;
    double visionHz_ = 591.25e6;
    std::vector<uint8_t> frame_;
    int frameW_ = 320;
    int frameH_ = 288;
    RingBuffer<float> audio_{48000};
    std::atomic<float> volume_{0.7f};
    std::atomic<bool> mute_{false};
    std::atomic<bool> locked_{false};
    std::atomic<float> syncScore_{0.0f};
    std::atomic<bool> scanning_{false};
    std::atomic<float> scanProgress_{0.0f};
    std::vector<AnalogScanHit> hits_;
    std::string message_;
    float simPhase_ = 0.0f;
    int simLine_ = 0;
};

}  // namespace nesdr
