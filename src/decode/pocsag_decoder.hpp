#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nesdr {

uint32_t pocsagChecksum(uint32_t data21);
std::vector<uint32_t> encodePocsagAlpha(uint32_t ric, const std::string& text);
std::vector<float> modulatePocsag(const std::vector<uint32_t>& codewords, double sampleRate, int baud,
                                  float amplitude = 0.8f);

class PocsagDecoder {
public:
    void reset();
    void pushAudio(const float* samples, size_t n, double sampleRate);
    const std::vector<std::string>& messages() const { return messages_; }
    std::string lastMessage() const { return messages_.empty() ? std::string() : messages_.back(); }

private:
    void consumeBit(int bit);
    void finishBatch();

    double sampleRate_ = 0.0;
    int baud_ = 1200;
    double phase_ = 0.0;
    float dc_ = 0.0f;
    uint32_t shift_ = 0;
    int bits_ = 0;
    bool synced_ = false;
    int wordIndex_ = 0;
    uint32_t batch_[16] = {};
    std::string pending_;
    std::vector<int> msgBits_;
    uint32_t ric_ = 0;
    bool collecting_ = false;
    std::vector<std::string> messages_;
};

}  // namespace nesdr
