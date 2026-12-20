#include "dsp/rds.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <numbers>

namespace nesdr {

static constexpr uint16_t kGen = 0x5B9;
static constexpr uint16_t kOffA = 0x0FC;
static constexpr uint16_t kOffB = 0x198;
static constexpr uint16_t kOffC = 0x168;
static constexpr uint16_t kOffCp = 0x350;
static constexpr uint16_t kOffD = 0x1B4;

static uint16_t crc10(uint16_t data) {
    uint32_t reg = static_cast<uint32_t>(data) << 10;
    for (int i = 25; i >= 10; --i) {
        if (reg & (1u << i)) {
            reg ^= static_cast<uint32_t>(kGen) << (i - 10);
        }
    }
    return static_cast<uint16_t>(reg & 0x3FFu);
}

uint16_t rdsCheckword(uint16_t data, uint16_t offset) {
    return static_cast<uint16_t>(crc10(data) ^ offset);
}

uint32_t rdsEncodeBlock(uint16_t data, uint16_t offset) {
    return (static_cast<uint32_t>(data) << 10) | rdsCheckword(data, offset);
}

bool rdsDecodeBlock(uint32_t block, uint16_t offset, uint16_t& data) {
    block &= 0x03FFFFFFu;
    data = static_cast<uint16_t>(block >> 10);
    const uint16_t check = static_cast<uint16_t>(block & 0x3FFu);
    return check == rdsCheckword(data, offset);
}

static uint16_t offsetFor(int index, bool versionB) {
    switch (index) {
        case 0: return kOffA;
        case 1: return kOffB;
        case 2: return versionB ? kOffCp : kOffC;
        default: return kOffD;
    }
}

void RdsEncoder::setPs(std::string ps) {
    if (ps.size() > 8) ps.resize(8);
    while (ps.size() < 8) ps.push_back(' ');
    ps_ = std::move(ps);
}

void RdsEncoder::setRadioText(std::string text) {
    if (text.size() > 64) text.resize(64);
    while (text.size() < 64) text.push_back(' ');
    rt_ = std::move(text);
}

std::vector<uint32_t> RdsEncoder::nextGroupBlocks() {
    const bool textGroup = (groupIndex_ & 1) != 0;
    uint16_t b = 0;
    uint16_t c = 0;
    uint16_t d = 0;
    if (!textGroup) {
        const int seg = psSeg_ & 3;
        b = static_cast<uint16_t>((0u << 12) | (1u << 10) | (seg & 3));
        c = 0xE000;
        const char c0 = ps_[static_cast<size_t>(seg * 2)];
        const char c1 = ps_[static_cast<size_t>(seg * 2 + 1)];
        d = static_cast<uint16_t>((static_cast<uint8_t>(c0) << 8) | static_cast<uint8_t>(c1));
        psSeg_ = (psSeg_ + 1) & 3;
    } else {
        const int seg = rtSeg_ & 15;
        b = static_cast<uint16_t>((2u << 12) | (1u << 10) | (seg & 15));
        const char c0 = rt_[static_cast<size_t>(seg * 4)];
        const char c1 = rt_[static_cast<size_t>(seg * 4 + 1)];
        const char c2 = rt_[static_cast<size_t>(seg * 4 + 2)];
        const char c3 = rt_[static_cast<size_t>(seg * 4 + 3)];
        c = static_cast<uint16_t>((static_cast<uint8_t>(c0) << 8) | static_cast<uint8_t>(c1));
        d = static_cast<uint16_t>((static_cast<uint8_t>(c2) << 8) | static_cast<uint8_t>(c3));
        rtSeg_ = (rtSeg_ + 1) & 15;
    }
    ++groupIndex_;
    return {rdsEncodeBlock(pi_, kOffA), rdsEncodeBlock(b, kOffB), rdsEncodeBlock(c, kOffC),
            rdsEncodeBlock(d, kOffD)};
}

void RdsEncoder::fillBits() {
    bits_.clear();
    bitPos_ = 0;
    const auto blocks = nextGroupBlocks();
    for (uint32_t block : blocks) {
        for (int i = 25; i >= 0; --i) {
            const int bit = static_cast<int>((block >> i) & 1u);
            prevDiff_ ^= bit;
            bits_.push_back(prevDiff_);
        }
    }
}

float RdsEncoder::nextBaseband(double sampleRate) {
    if (bits_.empty() || bitPos_ >= bits_.size()) {
        fillBits();
    }
    const double samplesPerBit = sampleRate / 1187.5;
    const int bit = bits_[bitPos_];
    const bool firstHalf = bitPhase_ < samplesPerBit * 0.5;
    float sym = 0.0f;
    if (bit) {
        sym = firstHalf ? 1.0f : -1.0f;
    } else {
        sym = firstHalf ? -1.0f : 1.0f;
    }
    bitPhase_ += 1.0;
    if (bitPhase_ >= samplesPerBit) {
        bitPhase_ -= samplesPerBit;
        ++bitPos_;
    }
    return sym;
}

void RdsEncoder::addToMpx(float* mpx, size_t n, double sampleRate, float level) {
    const double w = 2.0 * std::numbers::pi * 57000.0 / sampleRate;
    for (size_t i = 0; i < n; ++i) {
        const float bb = nextBaseband(sampleRate);
        mpx[i] += level * bb * static_cast<float>(std::cos(subPhase_));
        subPhase_ += w;
        if (subPhase_ > 2.0 * std::numbers::pi) subPhase_ -= 2.0 * std::numbers::pi;
    }
}

void generateWfmRds(Complex* x, size_t n, double fs, double offsetHz, double toneHz, double deviationHz,
                    float amp, double& carrierPhase, double& tonePhase, RdsEncoder& rds) {
    const double toneStep = 2.0 * std::numbers::pi * toneHz / fs;
    const double pilotStep = 2.0 * std::numbers::pi * 19000.0 / fs;
    const double carStep = 2.0 * std::numbers::pi * offsetHz / fs;
    double pilotPhase = 0.0;
    std::vector<float> mpx(n);
    for (size_t i = 0; i < n; ++i) {
        mpx[i] = 0.40f * static_cast<float>(std::sin(tonePhase)) +
                 0.08f * static_cast<float>(std::sin(pilotPhase));
        tonePhase += toneStep;
        pilotPhase += pilotStep;
    }
    rds.addToMpx(mpx.data(), n, fs, 0.12f);
    for (size_t i = 0; i < n; ++i) {
        carrierPhase += carStep + 2.0 * std::numbers::pi * deviationHz * static_cast<double>(mpx[i]) / fs;
        if (carrierPhase > 2.0 * std::numbers::pi) carrierPhase -= 2.0 * std::numbers::pi;
        if (carrierPhase < -2.0 * std::numbers::pi) carrierPhase += 2.0 * std::numbers::pi;
        x[i] += Complex{amp * static_cast<float>(std::cos(carrierPhase)),
                        amp * static_cast<float>(std::sin(carrierPhase))};
    }
}

void RdsDecoder::reset() {
    sampleRate_ = 0.0;
    ncoPhase_ = 0.0;
    iLp_ = qLp_ = 0.0f;
    hist_.clear();
    samplesPerBit_ = 0;
    bitClock_ = 0.0;
    phaseOffset_ = 0;
    bitsSinceSearch_ = 0;
    prevBit_ = 0;
    shift_ = 0;
    bits_ = 0;
    synced_ = false;
    blockIndex_ = 0;
    syncLoss_ = 0;
    goodGroups_ = 0;
    pi_ = 0;
    ps_.assign(8, ' ');
    rt_.assign(64, ' ');
    std::memset(psBuf_, ' ', 8);
    psBuf_[8] = 0;
    std::memset(rtBuf_, ' ', 64);
    rtBuf_[64] = 0;
}

void RdsDecoder::consumeBit(int diffBit) {
    const int bit = diffBit ^ prevBit_;
    prevBit_ = diffBit;
    shift_ = ((shift_ << 1) | static_cast<uint32_t>(bit & 1)) & 0x03FFFFFFu;
    ++bits_;
    if (!synced_) {
        if (bits_ < 26) return;
        for (int off = 0; off < 4; ++off) {
            uint16_t data = 0;
            if (rdsDecodeBlock(shift_, offsetFor(off, false), data) ||
                (off == 2 && rdsDecodeBlock(shift_, kOffCp, data))) {
                synced_ = true;
                blockIndex_ = (off + 1) & 3;
                bits_ = 0;
                shift_ = 0;
                syncLoss_ = 0;
                if (off == 0) {
                    pi_ = data;
                    blocks_[0] = data;
                }
                return;
            }
        }
        return;
    }

    if (bits_ < 26) return;
    bits_ = 0;
    uint16_t data = 0;
    bool ok = rdsDecodeBlock(shift_, offsetFor(blockIndex_, false), data);
    if (!ok && blockIndex_ == 2) {
        ok = rdsDecodeBlock(shift_, kOffCp, data);
    }
    shift_ = 0;
    if (!ok) {
        ++syncLoss_;
        if (syncLoss_ > 6) {
            synced_ = false;
            bits_ = 0;
            phaseOffset_ = 0;
        }
        blockIndex_ = 0;
        return;
    }
    syncLoss_ = 0;
    blocks_[blockIndex_] = data;
    if (blockIndex_ == 0) pi_ = data;
    if (blockIndex_ == 3) handleGroup();
    blockIndex_ = (blockIndex_ + 1) & 3;
}

void RdsDecoder::handleGroup() {
    const uint16_t b = blocks_[1];
    const int groupType = (b >> 12) & 0xF;
    const bool versionB = ((b >> 11) & 1) != 0;
    if (groupType == 0) {
        const int seg = b & 0x3;
        const uint16_t d = blocks_[3];
        const char a = static_cast<char>((d >> 8) & 0xFF);
        const char c = static_cast<char>(d & 0xFF);
        if (a >= 32 && a < 127) psBuf_[seg * 2] = a;
        if (c >= 32 && c < 127) psBuf_[seg * 2 + 1] = c;
        ps_.assign(psBuf_, 8);
        ++goodGroups_;
    } else if (groupType == 2) {
        const int seg = b & 0xF;
        auto put = [&](int idx, char ch) {
            if (idx >= 0 && idx < 64 && ch >= 32 && ch < 127) rtBuf_[idx] = ch;
        };
        if (!versionB) {
            const int base = seg * 4;
            put(base, static_cast<char>((blocks_[2] >> 8) & 0xFF));
            put(base + 1, static_cast<char>(blocks_[2] & 0xFF));
            put(base + 2, static_cast<char>((blocks_[3] >> 8) & 0xFF));
            put(base + 3, static_cast<char>(blocks_[3] & 0xFF));
        } else {
            const int base = seg * 2;
            put(base, static_cast<char>((blocks_[3] >> 8) & 0xFF));
            put(base + 1, static_cast<char>(blocks_[3] & 0xFF));
        }
        rt_.assign(rtBuf_, 64);
        ++goodGroups_;
    }
}

void RdsDecoder::emitBit(int start) {
    const int span = samplesPerBit_;
    if (start < 0 || start + span > static_cast<int>(hist_.size())) return;
    const int half = span / 2;
    float a = 0.0f;
    float b = 0.0f;
    for (int k = 0; k < half; ++k) a += hist_[static_cast<size_t>(start + k)];
    for (int k = half; k < span; ++k) b += hist_[static_cast<size_t>(start + k)];
    consumeBit((a - b) >= 0.0f ? 1 : 0);
}

void RdsDecoder::pushMpx(const float* mpx, size_t n, double sampleRate) {
    if (sampleRate <= 0.0 || n == 0 || mpx == nullptr) return;
    if (sampleRate_ != sampleRate) {
        reset();
        sampleRate_ = sampleRate;
        samplesPerBit_ = std::max(16, static_cast<int>(std::lround(sampleRate / 1187.5)));
    }
    const double w = 2.0 * std::numbers::pi * 57000.0 / sampleRate;
    const float alpha = static_cast<float>(1.0 - std::exp(-2.0 * std::numbers::pi * 2400.0 / sampleRate));
    const double samplesPerBit = sampleRate / 1187.5;

    for (size_t i = 0; i < n; ++i) {
        const float c = static_cast<float>(std::cos(ncoPhase_));
        const float s = static_cast<float>(std::sin(ncoPhase_));
        iLp_ += alpha * (mpx[i] * c - iLp_);
        qLp_ += alpha * (mpx[i] * s - qLp_);
        ncoPhase_ += w - 0.15 * static_cast<double>(iLp_ * qLp_);
        if (ncoPhase_ > 2.0 * std::numbers::pi) ncoPhase_ -= 2.0 * std::numbers::pi;
        if (ncoPhase_ < 0.0) ncoPhase_ += 2.0 * std::numbers::pi;

        hist_.push_back(iLp_);
        bitClock_ += 1.0;
        if (bitClock_ < samplesPerBit) continue;
        bitClock_ -= samplesPerBit;
        ++bitsSinceSearch_;

        if (static_cast<int>(hist_.size()) < samplesPerBit_ * 2) continue;

        if (!synced_ && (bitsSinceSearch_ % 8) == 0) {
            float best = -1.0f;
            int bestOff = phaseOffset_;
            const int maxOff = samplesPerBit_;
            for (int off = 0; off < maxOff; off += std::max(1, samplesPerBit_ / 24)) {
                const int start = static_cast<int>(hist_.size()) - samplesPerBit_ - off;
                if (start < 0) break;
                const int half = samplesPerBit_ / 2;
                float a = 0.0f, b = 0.0f;
                for (int k = 0; k < half; ++k) a += hist_[static_cast<size_t>(start + k)];
                for (int k = half; k < samplesPerBit_; ++k) b += hist_[static_cast<size_t>(start + k)];
                const float sc = std::fabs(a - b);
                if (sc > best) {
                    best = sc;
                    bestOff = off;
                }
            }
            phaseOffset_ = bestOff;
        }

        const int start = static_cast<int>(hist_.size()) - samplesPerBit_ - phaseOffset_;
        emitBit(start);

        if (hist_.size() > static_cast<size_t>(samplesPerBit_ * 4)) {
            const size_t drop = static_cast<size_t>(samplesPerBit_ * 2);
            hist_.erase(hist_.begin(), hist_.begin() + static_cast<std::ptrdiff_t>(drop));
        }
    }
}

}  // namespace nesdr
