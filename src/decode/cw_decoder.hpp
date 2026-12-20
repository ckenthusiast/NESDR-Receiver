#pragma once

#include <string>
#include <vector>

namespace nesdr {

std::vector<float> encodeMorse(const std::string& text, double sampleRate, double wpm, double toneHz,
                               float amplitude = 0.6f);

class CwDecoder {
public:
    void reset();
    void pushAudio(const float* samples, size_t n, double sampleRate);
    const std::string& text() const { return text_; }
    float wpm() const { return wpm_; }

private:
    void onMark(double seconds);
    void onGap(double seconds);
    void flushSymbol();

    double sampleRate_ = 0.0;
    float env_ = 0.0f;
    float peak_ = 0.05f;
    float floor_ = 0.001f;
    bool keyed_ = false;
    double markSec_ = 0.0;
    double gapSec_ = 0.0;
    double ditSec_ = 0.06;
    float wpm_ = 20.0f;
    std::string symbol_;
    std::string text_;
    float tonePhase_ = 0.0f;
    float i_ = 0.0f;
    float q_ = 0.0f;
};

}  // namespace nesdr
