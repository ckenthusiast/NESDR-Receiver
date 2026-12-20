#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nesdr {

struct AprsFrame {
    std::string dest;
    std::string source;
    std::string path;
    std::string info;
    std::string summary;
};

uint16_t ax25Crc(const uint8_t* data, size_t n);
std::vector<uint8_t> buildAx25Ui(const std::string& dest, const std::string& source, const std::string& info);
std::vector<float> modulateAprs(const std::vector<uint8_t>& ax25, double sampleRate, float amplitude = 0.7f);
bool decodeAx25(const uint8_t* bytes, size_t n, AprsFrame& out);

class AprsDecoder {
public:
    void reset();
    void pushAudio(const float* samples, size_t n, double sampleRate);
    const std::vector<AprsFrame>& frames() const { return frames_; }
    std::string lastSummary() const;

private:
    void consumeBit(int bit);

    double sampleRate_ = 0.0;
    double baudPhase_ = 0.0;
    float markI_ = 0, markQ_ = 0, spaceI_ = 0, spaceQ_ = 0;
    float markPh_ = 0, spacePh_ = 0;
    int prevTone_ = 1;
    int lastSampleTone_ = 1;
    int bitPhaseSearch_ = 0;

    uint32_t shift_ = 0;
    bool inFrame_ = false;
    int ones_ = 0;
    std::vector<uint8_t> bytes_;
    uint8_t cur_ = 0;
    int bitCount_ = 0;
    std::vector<AprsFrame> frames_;
};

}  // namespace nesdr
