#pragma once

#include "util/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace nesdr {

uint16_t rdsCheckword(uint16_t data, uint16_t offset);
uint32_t rdsEncodeBlock(uint16_t data, uint16_t offset);
bool rdsDecodeBlock(uint32_t block, uint16_t offset, uint16_t& data);

class RdsEncoder {
public:
    void setPi(uint16_t pi) { pi_ = pi; }
    void setPs(std::string ps);
    void setRadioText(std::string text);
    const std::string& ps() const { return ps_; }
    const std::string& radioText() const { return rt_; }

    float nextBaseband(double sampleRate);
    void addToMpx(float* mpx, size_t n, double sampleRate, float level = 0.08f);
    std::vector<uint32_t> nextGroupBlocks();

private:
    void fillBits();

    uint16_t pi_ = 0x1234;
    std::string ps_ = "SIM FM 1";
    std::string rt_ = "NESDR simulated broadcast";
    int groupIndex_ = 0;
    int psSeg_ = 0;
    int rtSeg_ = 0;
    std::vector<int> bits_;
    size_t bitPos_ = 0;
    int prevDiff_ = 0;
    double bitPhase_ = 0.0;
    double subPhase_ = 0.0;
};

class RdsDecoder {
public:
    void reset();
    void pushMpx(const float* mpx, size_t n, double sampleRate);

    bool synced() const { return synced_; }
    const std::string& ps() const { return ps_; }
    const std::string& radioText() const { return rt_; }
    uint16_t pi() const { return pi_; }
    int goodGroups() const { return goodGroups_; }

private:
    void consumeBit(int diffBit);
    void handleGroup();
    void emitBit(int start);

    double sampleRate_ = 0.0;
    double ncoPhase_ = 0.0;
    float iLp_ = 0.0f;
    float qLp_ = 0.0f;
    std::vector<float> hist_;
    int samplesPerBit_ = 0;
    double bitClock_ = 0.0;
    int phaseOffset_ = 0;
    int bitsSinceSearch_ = 0;
    int prevBit_ = 0;

    uint32_t shift_ = 0;
    int bits_ = 0;
    bool synced_ = false;
    int blockIndex_ = 0;
    uint16_t blocks_[4] = {};
    int syncLoss_ = 0;
    int goodGroups_ = 0;

    uint16_t pi_ = 0;
    std::string ps_ = "        ";
    std::string rt_ = std::string(64, ' ');
    char psBuf_[9] = "        ";
    char rtBuf_[65] = {};
};

void generateWfmRds(Complex* x, size_t n, double fs, double offsetHz, double toneHz, double deviationHz,
                    float amp, double& carrierPhase, double& tonePhase, RdsEncoder& rds);

}  // namespace nesdr
