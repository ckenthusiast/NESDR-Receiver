#include "decode/pocsag_decoder.hpp"

#include <algorithm>
#include <cmath>

namespace nesdr {

static constexpr uint32_t kSync = 0x7CD215D8u;
static constexpr uint32_t kIdle = 0x7A89C197u;

uint32_t pocsagChecksum(uint32_t data21) {
    uint32_t reg = (data21 & 0x1FFFFFu) << 10;
    for (int i = 30; i >= 10; --i) {
        if (reg & (1u << i)) reg ^= 0x769u << (i - 10);
    }
    uint32_t cw = ((data21 & 0x1FFFFFu) << 11) | ((reg & 0x3FFu) << 1);
    uint32_t parity = cw;
    parity ^= parity >> 16;
    parity ^= parity >> 8;
    parity ^= parity >> 4;
    parity ^= parity >> 2;
    parity ^= parity >> 1;
    if (parity & 1u) cw |= 1u;
    return cw;
}

static bool pocsagValid(uint32_t cw) {
    const uint32_t data = cw >> 11;
    return pocsagChecksum(data) == cw;
}

std::vector<uint32_t> encodePocsagAlpha(uint32_t ric, const std::string& text) {
    std::vector<uint32_t> words(16, kIdle);
    const uint32_t addr = (ric >> 3) & 0x3FFFFu;
    const int frame = static_cast<int>(ric & 7u);
    words[static_cast<size_t>(frame * 2)] = pocsagChecksum(addr << 2);  // function 0, address word MSB 0

    // Pack 7-bit chars LSB first into 20-bit message fields.
    std::vector<int> bits;
    for (unsigned char c : text) {
        for (int i = 0; i < 7; ++i) bits.push_back((c >> i) & 1);
    }
    while (bits.size() % 20 != 0) bits.push_back(0);

    size_t slot = static_cast<size_t>(frame * 2 + 1);
    for (size_t b = 0; b < bits.size(); b += 20) {
        uint32_t data = 1u << 20;  // message codeword flag in bit 20 of the 21-bit field
        for (int i = 0; i < 20; ++i) {
            if (bits[b + static_cast<size_t>(i)]) data |= (1u << i);
        }
        if (slot >= words.size()) break;
        words[slot] = pocsagChecksum(data);
        slot += 1;
        if ((slot & 1u) == 0 && slot < words.size()) {
            // stay sequential through the batch
        }
    }
    return words;
}

std::vector<float> modulatePocsag(const std::vector<uint32_t>& codewords, double sampleRate, int baud,
                                  float amplitude) {
    std::vector<float> audio;
    const double spb = sampleRate / std::max(1, baud);
    double t = 0.0;
    auto emitWord = [&](uint32_t cw) {
        for (int i = 31; i >= 0; --i) {
            const int bit = static_cast<int>((cw >> i) & 1u);
            const int n = std::max(1, static_cast<int>(std::lround((t + 1.0) * spb) - std::lround(t * spb)));
            for (int k = 0; k < n; ++k) audio.push_back(bit ? amplitude : -amplitude);
            t += 1.0;
        }
    };
    // preamble of alternating bits
    for (int i = 0; i < 576; ++i) {
        const int n = std::max(1, static_cast<int>(std::lround((t + 1.0) * spb) - std::lround(t * spb)));
        const float v = (i & 1) ? amplitude : -amplitude;
        for (int k = 0; k < n; ++k) audio.push_back(v);
        t += 1.0;
    }
    emitWord(kSync);
    for (uint32_t cw : codewords) emitWord(cw);
    return audio;
}

void PocsagDecoder::reset() {
    sampleRate_ = 0.0;
    baud_ = 1200;
    phase_ = 0.0;
    dc_ = 0.0f;
    shift_ = 0;
    bits_ = 0;
    synced_ = false;
    wordIndex_ = 0;
    pending_.clear();
    ric_ = 0;
    collecting_ = false;
    msgBits_.clear();
    messages_.clear();
}

void PocsagDecoder::finishBatch() {
    for (int i = 0; i < 16; ++i) {
        const uint32_t cw = batch_[i];
        if (cw == kIdle || !pocsagValid(cw)) continue;
        const uint32_t data = cw >> 11;
        if ((data & (1u << 20)) == 0) {
            if (collecting_ && !pending_.empty()) {
                messages_.push_back(std::to_string(ric_) + ": " + pending_);
            }
            ric_ = ((data >> 2) & 0x3FFFFu) << 3;
            ric_ |= static_cast<uint32_t>(i / 2);
            pending_.clear();
            msgBits_.clear();
            collecting_ = true;
        } else if (collecting_) {
            for (int b = 0; b < 20; ++b) msgBits_.push_back((data >> b) & 1);
            while (msgBits_.size() >= 7) {
                int ch = 0;
                for (int k = 0; k < 7; ++k) ch |= msgBits_[static_cast<size_t>(k)] << k;
                msgBits_.erase(msgBits_.begin(), msgBits_.begin() + 7);
                if (ch >= 32 && ch < 127) pending_.push_back(static_cast<char>(ch));
            }
        }
    }
    if (collecting_ && !pending_.empty()) {
        messages_.push_back(std::to_string(ric_) + ": " + pending_);
        if (messages_.size() > 32) messages_.erase(messages_.begin());
        pending_.clear();
        collecting_ = false;
    }
}

void PocsagDecoder::consumeBit(int bit) {
    shift_ = (shift_ << 1) | static_cast<uint32_t>(bit & 1);
    ++bits_;
    if (!synced_) {
        if (shift_ == kSync || shift_ == ~kSync) {
            synced_ = true;
            bits_ = 0;
            wordIndex_ = 0;
        }
        return;
    }
    if (bits_ < 32) return;
    bits_ = 0;
    batch_[wordIndex_++] = shift_;
    if (wordIndex_ >= 16) {
        finishBatch();
        synced_ = false;
        wordIndex_ = 0;
    }
}

void PocsagDecoder::pushAudio(const float* samples, size_t n, double sampleRate) {
    if (!samples || n == 0 || sampleRate <= 0.0) return;
    if (sampleRate_ != sampleRate) {
        reset();
        sampleRate_ = sampleRate;
    }
    const double spb = sampleRate / static_cast<double>(baud_);
    for (size_t i = 0; i < n; ++i) {
        dc_ += 0.001f * (samples[i] - dc_);
        phase_ += 1.0;
        if (phase_ >= spb) {
            phase_ -= spb;
            consumeBit((samples[i] - dc_) >= 0.0f ? 1 : 0);
        }
    }
}

}  // namespace nesdr
