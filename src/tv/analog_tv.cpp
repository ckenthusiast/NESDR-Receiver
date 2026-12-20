#include "tv/analog_tv.hpp"

#include "app/radio_engine.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace nesdr {
namespace {

const std::vector<AnalogPreset>& buildPresets() {
    static std::vector<AnalogPreset> presets;
    if (!presets.empty()) return presets;
    presets.push_back({"UK VHF Ch 1", 45.00e6, "VHF"});
    presets.push_back({"EU VHF E2", 48.25e6, "VHF"});
    presets.push_back({"EU VHF E4", 62.25e6, "VHF"});
    presets.push_back({"Band III E5", 175.25e6, "VHF"});
    presets.push_back({"Band III E12", 224.25e6, "VHF"});
    for (int ch = 21; ch <= 69; ++ch) {
        static char names[49][16];
        const int idx = ch - 21;
        std::snprintf(names[idx], sizeof(names[idx]), "UHF Ch %d", ch);
        presets.push_back({names[idx], 471.25e6 + static_cast<double>(ch - 21) * 8.0e6, "UHF"});
    }
    presets.push_back({"Modulator Ch 36", 591.25e6, "Modulator"});
    presets.push_back({"FPV 900", 910.0e6, "FPV"});
    presets.push_back({"FPV 1.2 GHz", 1280.0e6, "FPV"});
    return presets;
}

}  // namespace

const std::vector<AnalogPreset>& analogTvPresets() { return buildPresets(); }

void synthesizePalIq(std::vector<Complex>& out, double sampleRate, int lines, float phase, int startLine) {
    const double lineRate = 15625.0;
    const int samplesPerLine = std::max(32, static_cast<int>(std::lround(sampleRate / lineRate)));
    out.resize(static_cast<size_t>(samplesPerLine * lines));
    for (int line = 0; line < lines; ++line) {
        const int frameLine = (startLine + line) % 312;
        for (int i = 0; i < samplesPerLine; ++i) {
            float level = 0.72f;
            if (frameLine < 6) {
                level = 0.08f;  // broad vertical sync
            } else if (i < samplesPerLine / 12) {
                level = 0.08f;  // horizontal sync tip
            } else {
                const int x = (i - samplesPerLine / 12) * 320 / std::max(1, samplesPerLine - samplesPerLine / 12);
                const int bar = (x / 40 + static_cast<int>(phase)) % 8;
                level = 0.28f + 0.08f * static_cast<float>(bar);
                if ((frameLine % 24) == 0 || (x % 40) == 0) level = 0.85f;
            }
            const size_t idx = static_cast<size_t>(line * samplesPerLine + i);
            out[idx] = Complex(level, 0.0f);
        }
    }
}

void AnalogTvDecoder::configure(double sampleRate, const AnalogTvControls& controls) {
    sampleRate_ = sampleRate > 1.0e6 ? sampleRate : 2.4e6;
    controls_ = controls;
    const bool pal = controls_.standard == AnalogStandard::Pal;
    const int nextW = 320;
    const int nextH = pal ? 288 : 240;
    const double lineRate = pal ? 15625.0 : 15734.0;
    samplesPerLine_ = (sampleRate_ / lineRate) * static_cast<double>(controls_.hHold);
    const size_t lineSamples = static_cast<size_t>(std::max(8.0, samplesPerLine_));
    if (line_.size() != lineSamples) line_.assign(lineSamples, 0.0f);
    if (width_ != nextW || height_ != nextH || rgb_.size() != static_cast<size_t>(nextW * nextH * 3)) {
        width_ = nextW;
        height_ = nextH;
        rgb_.assign(static_cast<size_t>(width_ * height_ * 3), 0);
    } else {
        width_ = nextW;
        height_ = nextH;
    }
}

void AnalogTvDecoder::reset() {
    linePhase_ = 0.0;
    lineIndex_ = 0;
    syncRun_ = 0;
    vsyncLines_ = 0;
    inSync_ = false;
    locked_ = false;
    lockedLines_ = 0;
    gain_ = 1.0f;
    dc_ = 0.0f;
    soundPhase_ = 0.0f;
    soundPrev_ = 0.0f;
    audioAcc_ = 0.0;
    audio_.clear();
}

float AnalogTvDecoder::sampleLevel(Complex x) const {
    float env = std::abs(x);
    if (controls_.invert) env = 1.0f - std::min(env, 1.0f);
    return env;
}

bool AnalogTvDecoder::process(const Complex* iq, size_t n) {
    if (!iq || n == 0) return false;
    audio_.clear();
    bool frameDone = false;
    const int lineSamples = std::max(8, static_cast<int>(std::lround(samplesPerLine_)));
    if (static_cast<int>(line_.size()) != lineSamples) line_.assign(static_cast<size_t>(lineSamples), 0.0f);

    double soundOffset = 0.0;
    if (controls_.sound == TvSoundCarrier::Uk6) soundOffset = 6.0e6;
    else if (controls_.sound == TvSoundCarrier::Eu55) soundOffset = 5.5e6;
    else if (controls_.sound == TvSoundCarrier::Us45) soundOffset = 4.5e6;

    for (size_t i = 0; i < n; ++i) {
        const float env = sampleLevel(iq[i]);
        dc_ = std::max(dc_ * 0.9995f, env);
        const float black = dc_ * 0.12f;
        const float span = std::max(0.05f, dc_ - black);
        float level = std::clamp((env - black) / span, 0.0f, 1.0f);
        level = std::clamp(level * controls_.contrast + controls_.brightness, 0.0f, 1.0f);
        // Sync tips sit well below the picture. Compare the raw envelope so
        // brightness and contrast sliders cannot hide the pulse.
        const bool sync = env < std::max(0.14f, dc_ * 0.22f);
        if (sync) {
            syncRun_++;
            inSync_ = true;
        } else if (inSync_) {
            // End of a sync pulse. A pulse near the expected line start nudges the PLL.
            if (syncRun_ > lineSamples / 20) {
                // Restart the line at the trailing edge of horizontal sync.
                linePhase_ = static_cast<double>(syncRun_);
                lockedLines_++;
                if (syncRun_ > lineSamples / 3) vsyncLines_++;
                else vsyncLines_ = 0;
            }
            syncRun_ = 0;
            inSync_ = false;
        }

        const int pos = static_cast<int>(linePhase_);
        if (pos >= 0 && pos < lineSamples) line_[static_cast<size_t>(pos)] = level;
        linePhase_ += 1.0;
        if (linePhase_ >= samplesPerLine_ * static_cast<double>(controls_.vHold)) {
            linePhase_ -= samplesPerLine_ * static_cast<double>(controls_.vHold);
            finishLine();
            if (vsyncLines_ >= 3 || lineIndex_ >= height_) {
                finishFrame();
                frameDone = true;
                lineIndex_ = 0;
                vsyncLines_ = 0;
            }
        }

        if (soundOffset > 0.0) {
            soundPhase_ += static_cast<float>(2.0 * 3.141592653589793 * soundOffset / sampleRate_);
            if (soundPhase_ > 6.2831853f) soundPhase_ -= 6.2831853f;
            const float mixI = iq[i].real() * std::cos(soundPhase_) - iq[i].imag() * std::sin(soundPhase_);
            const float demod = mixI - soundPrev_;
            soundPrev_ = mixI;
            audioAcc_ += 48000.0 / sampleRate_;
            if (audioAcc_ >= 1.0) {
                audioAcc_ -= 1.0;
                audio_.push_back(std::clamp(demod * 0.4f, -1.0f, 1.0f));
            }
        }
    }
    locked_ = lockedLines_ > 12;
    return frameDone;
}

void AnalogTvDecoder::finishLine() {
    if (lineIndex_ < 0 || lineIndex_ >= height_) {
        lineIndex_++;
        return;
    }
    const int lineSamples = static_cast<int>(line_.size());
    const int active0 = lineSamples / 8;
    for (int x = 0; x < width_; ++x) {
        const int src = active0 + x * std::max(1, lineSamples - active0) / width_;
        const float level = line_[static_cast<size_t>(std::clamp(src, 0, lineSamples - 1))];
        const uint8_t g = static_cast<uint8_t>(std::clamp(level, 0.0f, 1.0f) * 255.0f);
        const size_t o = static_cast<size_t>((lineIndex_ * width_ + x) * 3);
        rgb_[o] = g;
        rgb_[o + 1] = g;
        rgb_[o + 2] = g;
    }
    lineIndex_++;
}

void AnalogTvDecoder::finishFrame() {
    // Raster is already written line by line.
}

AnalogTvEngine::AnalogTvEngine() {
    decoder_.configure(2.4e6, controls_);
}

AnalogTvEngine::~AnalogTvEngine() { leave(); }

bool AnalogTvEngine::enter() {
    if (active_.load()) return true;
    if (!radio_) return false;
    simulated_ = radio_->sourceKind() == SourceKind::Simulated || !radio_->hardwareConnected();
    if (!simulated_) {
        if (!radio_->beginTvCapture(visionHz_, 2400000.0)) return false;
    }
    decoder_.configure(2400000.0, controls_);
    decoder_.reset();
    stop_ = false;
    active_ = true;
    {
        std::lock_guard<std::mutex> lock(mu_);
        message_ = simulated_ ? "Simulated PAL test pattern" : "Analogue TV SDR viewer";
    }
    worker_ = std::thread([this] { worker(); });
    return true;
}

void AnalogTvEngine::leave() {
    stop_ = true;
    scanning_ = false;
    if (worker_.joinable()) worker_.join();
    if (radio_ && radio_->tvCaptureActive()) radio_->endTvCapture();
    active_ = false;
}

void AnalogTvEngine::setControls(const AnalogTvControls& controls) {
    std::lock_guard<std::mutex> lock(mu_);
    const bool changed = controls.standard != controls_.standard || controls.hHold != controls_.hHold ||
                         controls.vHold != controls_.vHold || controls.contrast != controls_.contrast ||
                         controls.brightness != controls_.brightness || controls.invert != controls_.invert ||
                         controls.autoGain != controls_.autoGain || controls.sound != controls_.sound;
    controls_ = controls;
    if (changed) decoder_.configure(2400000.0, controls_);
}

AnalogTvControls AnalogTvEngine::controls() const {
    std::lock_guard<std::mutex> lock(mu_);
    return controls_;
}

void AnalogTvEngine::tune(double visionHz) {
    visionHz_ = visionHz;
    if (radio_ && radio_->tvCaptureActive()) radio_->setTvCenter(visionHz);
    decoder_.reset();
}

void AnalogTvEngine::startScan() {
    scanning_ = true;
    scanProgress_ = 0.0f;
    std::lock_guard<std::mutex> lock(mu_);
    hits_.clear();
    message_ = "Scanning analogue channels";
}

void AnalogTvEngine::stopScan() { scanning_ = false; }

void AnalogTvEngine::tick() {
    if (!active_.load() || !scanning_.load()) return;
    const auto& presets = analogTvPresets();
    static thread_local size_t index = 0;
    if (scanProgress_.load() <= 0.0f) index = 0;
    if (index >= presets.size()) {
        scanning_ = false;
        scanProgress_ = 1.0f;
        std::lock_guard<std::mutex> lock(mu_);
        message_ = "Analogue scan complete";
        return;
    }
    tune(presets[index].visionHz);
    const float score = simulated_ && (presets[index].visionHz > 470e6 && presets[index].visionHz < 480e6) ? 0.8f
                                                                                                         : syncScore_.load();
    if (score > 0.35f || (simulated_ && presets[index].visionHz == 471.25e6)) {
        AnalogScanHit hit;
        hit.name = presets[index].name;
        hit.visionHz = presets[index].visionHz;
        hit.syncScore = std::max(score, 0.5f);
        std::lock_guard<std::mutex> lock(mu_);
        hits_.push_back(hit);
    }
    index++;
    scanProgress_ = static_cast<float>(index) / static_cast<float>(presets.size());
}

bool AnalogTvEngine::copyFrame(std::vector<uint8_t>& rgb, int& width, int& height) {
    std::lock_guard<std::mutex> lock(mu_);
    if (frameW_ <= 0 || frameH_ <= 0) return false;
    if (frame_.size() != static_cast<size_t>(frameW_) * static_cast<size_t>(frameH_) * 3u) return false;
    rgb = frame_;
    width = frameW_;
    height = frameH_;
    return true;
}

std::vector<AnalogScanHit> AnalogTvEngine::scanHits() const {
    std::lock_guard<std::mutex> lock(mu_);
    return hits_;
}

std::string AnalogTvEngine::message() const {
    std::lock_guard<std::mutex> lock(mu_);
    return message_;
}

size_t AnalogTvEngine::pullAudio(float* out, size_t n) {
    const size_t got = audio_.read(out, n);
    if (got < n) std::fill(out + got, out + n, 0.0f);
    const bool mute = mute_.load();
    const float volume = volume_.load();
    for (size_t i = 0; i < n; ++i) out[i] = mute ? 0.0f : out[i] * volume;
    return got;
}

void AnalogTvEngine::setVolume(float volume, bool mute) {
    volume_ = volume;
    mute_ = mute;
}

void AnalogTvEngine::worker() {
    std::vector<Complex> iq(8192);
    while (!stop_.load()) {
        AnalogTvControls controls;
        {
            std::lock_guard<std::mutex> lock(mu_);
            controls = controls_;
        }
        size_t n = 0;
        if (simulated_) {
            synthesizePalIq(iq, 2400000.0, 16, simPhase_, simLine_);
            n = iq.size();
            simPhase_ += 0.15f;
            simLine_ += 16;
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        } else if (radio_) {
            n = radio_->readTvIq(iq.data(), iq.size());
            if (n == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
        }
        bool frame = false;
        bool locked = false;
        std::vector<uint8_t> rgb;
        std::vector<float> audio;
        int width = 0;
        int height = 0;
        {
            std::lock_guard<std::mutex> lock(mu_);
            frame = decoder_.process(iq.data(), n);
            locked = decoder_.locked();
            if (frame) {
                rgb = decoder_.rgb();
                width = decoder_.width();
                height = decoder_.height();
            }
            audio = decoder_.audio();
        }
        locked_ = locked;
        syncScore_ = locked ? 0.9f : 0.1f;
        if (frame && width > 0 && height > 0 &&
            rgb.size() == static_cast<size_t>(width) * static_cast<size_t>(height) * 3u) {
            std::lock_guard<std::mutex> lock(mu_);
            frame_ = std::move(rgb);
            frameW_ = width;
            frameH_ = height;
        }
        if (!audio.empty()) audio_.write(audio.data(), audio.size());
    }
}

}  // namespace nesdr
