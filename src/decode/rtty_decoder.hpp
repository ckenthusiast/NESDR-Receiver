#pragma once

#include <string>
#include <vector>

namespace nesdr {

std::vector<float> encodeRtty(const std::string& text, double sampleRate, double markHz = 2125.0,
                              double spaceHz = 2295.0, float amplitude = 0.6f);

class RttyDecoder {
public:
    void reset();
    void pushAudio(const float* samples, size_t n, double sampleRate);
    const std::string& text() const { return text_; }

private:
    void consumeBit(int bit);

    double sampleRate_ = 0.0;
    float markI_ = 0, markQ_ = 0, spaceI_ = 0, spaceQ_ = 0;
    float markPh_ = 0, spacePh_ = 0;
    int state_ = 0;  // 0 idle, 1 data, 2 wait for mark
    double timer_ = 0.0;
    int bitIndex_ = 0;
    int data_ = 0;
    bool figs_ = false;
    int lastLevel_ = 1;
    std::string text_;
};

}  // namespace nesdr
