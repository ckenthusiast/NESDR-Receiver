#include "decode/aprs_decoder.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace nesdr {

uint16_t ax25Crc(const uint8_t* data, size_t n) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < n; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            if (crc & 1) crc = static_cast<uint16_t>((crc >> 1) ^ 0x8408);
            else crc = static_cast<uint16_t>(crc >> 1);
        }
    }
    return static_cast<uint16_t>(crc ^ 0xFFFF);
}

static void appendAddress(std::vector<uint8_t>& out, const std::string& call, bool last) {
    std::string c = call;
    int ssid = 0;
    const auto dash = c.find('-');
    if (dash != std::string::npos) {
        ssid = std::atoi(c.c_str() + dash + 1);
        c = c.substr(0, dash);
    }
    while (c.size() < 6) c.push_back(' ');
    if (c.size() > 6) c.resize(6);
    for (char ch : c) out.push_back(static_cast<uint8_t>(std::toupper(static_cast<unsigned char>(ch)) << 1));
    uint8_t ss = static_cast<uint8_t>(0x60 | ((ssid & 0x0F) << 1) | (last ? 1 : 0));
    out.push_back(ss);
}

std::vector<uint8_t> buildAx25Ui(const std::string& dest, const std::string& source, const std::string& info) {
    std::vector<uint8_t> f;
    appendAddress(f, dest, false);
    appendAddress(f, source, true);
    f.push_back(0x03);
    f.push_back(0xF0);
    for (unsigned char c : info) f.push_back(c);
    const uint16_t crc = ax25Crc(f.data(), f.size());
    f.push_back(static_cast<uint8_t>(crc & 0xFF));
    f.push_back(static_cast<uint8_t>(crc >> 8));
    return f;
}

static std::string readAddress(const uint8_t* p) {
    std::string call;
    for (int i = 0; i < 6; ++i) {
        const char c = static_cast<char>(p[i] >> 1);
        if (c != ' ') call.push_back(c);
    }
    const int ssid = (p[6] >> 1) & 0x0F;
    if (ssid) call += "-" + std::to_string(ssid);
    return call;
}

bool decodeAx25(const uint8_t* bytes, size_t n, AprsFrame& out) {
    if (n < 16) return false;
    const uint16_t got = static_cast<uint16_t>(bytes[n - 2] | (bytes[n - 1] << 8));
    if (ax25Crc(bytes, n - 2) != got) return false;
    out.dest = readAddress(bytes);
    out.source = readAddress(bytes + 7);
    size_t off = 14;
    out.path.clear();
    if ((bytes[13] & 1) == 0) {
        while (off + 7 <= n - 2) {
            if (!out.path.empty()) out.path += ",";
            out.path += readAddress(bytes + off);
            const bool last = (bytes[off + 6] & 1) != 0;
            off += 7;
            if (last) break;
        }
    }
    if (off + 2 > n - 2) return false;
    off += 2;  // control + pid
    out.info.assign(reinterpret_cast<const char*>(bytes + off), n - 2 - off);
    out.summary = out.source + ">" + out.dest;
    if (!out.path.empty()) out.summary += "," + out.path;
    out.summary += ": " + out.info;
    return true;
}

std::vector<float> modulateAprs(const std::vector<uint8_t>& ax25, double sampleRate, float amplitude) {
    // HDLC bits, LSB first, stuffed, NRZI, then Bell 202.
    std::vector<int> bits;
    auto pushFlag = [&]() {
        for (int i = 0; i < 8; ++i) bits.push_back((0x7E >> i) & 1);
    };
    for (int i = 0; i < 16; ++i) pushFlag();
    int ones = 0;
    auto pushBit = [&](int bit) {
        bits.push_back(bit);
        if (bit) {
            if (++ones == 5) {
                bits.push_back(0);
                ones = 0;
            }
        } else {
            ones = 0;
        }
    };
    for (uint8_t byte : ax25) {
        for (int i = 0; i < 8; ++i) pushBit((byte >> i) & 1);
    }
    for (int i = 0; i < 4; ++i) pushFlag();

    std::vector<float> audio;
    const double spb = sampleRate / 1200.0;
    double phase = 0.0;
    int nrzi = 1;
    double t = 0.0;
    for (int bit : bits) {
        if (bit == 0) nrzi ^= 1;
        const double freq = nrzi ? 1200.0 : 2200.0;
        const int n = std::max(1, static_cast<int>(std::lround((t + 1.0) * spb) - std::lround(t * spb)));
        for (int i = 0; i < n; ++i) {
            audio.push_back(amplitude * static_cast<float>(std::sin(phase)));
            phase += 2.0 * std::numbers::pi * freq / sampleRate;
        }
        t += 1.0;
    }
    return audio;
}

void AprsDecoder::reset() {
    sampleRate_ = 0.0;
    baudPhase_ = 0.0;
    markI_ = markQ_ = spaceI_ = spaceQ_ = 0.0f;
    markPh_ = spacePh_ = 0.0f;
    prevTone_ = 1;
    lastSampleTone_ = 1;
    shift_ = 0;
    inFrame_ = false;
    ones_ = 0;
    bytes_.clear();
    cur_ = 0;
    bitCount_ = 0;
    frames_.clear();
}

void AprsDecoder::consumeBit(int nrziLevel) {
    const int bit = (nrziLevel == prevTone_) ? 1 : 0;
    prevTone_ = nrziLevel;
    shift_ = (shift_ >> 1) | (static_cast<uint32_t>(bit) << 7);
    if ((shift_ & 0xFF) == 0x7E) {
        if (inFrame_ && bytes_.size() >= 16) {
            AprsFrame frame;
            if (decodeAx25(bytes_.data(), bytes_.size(), frame)) {
                frames_.push_back(frame);
                if (frames_.size() > 32) frames_.erase(frames_.begin());
            }
        }
        inFrame_ = true;
        bytes_.clear();
        cur_ = 0;
        bitCount_ = 0;
        ones_ = 0;
        return;
    }
    if (!inFrame_) return;
    if (bit) {
        ++ones_;
        cur_ = static_cast<uint8_t>(cur_ | (1u << bitCount_));
        ++bitCount_;
    } else {
        if (ones_ == 5) {
            // stuffed zero
            ones_ = 0;
            return;
        }
        ones_ = 0;
        ++bitCount_;
    }
    if (bitCount_ == 8) {
        bytes_.push_back(cur_);
        cur_ = 0;
        bitCount_ = 0;
        if (bytes_.size() > 330) {
            inFrame_ = false;
            bytes_.clear();
        }
    }
}

void AprsDecoder::pushAudio(const float* samples, size_t n, double sampleRate) {
    if (!samples || n == 0 || sampleRate <= 0.0) return;
    if (sampleRate_ != sampleRate) {
        reset();
        sampleRate_ = sampleRate;
    }
    const float wm = static_cast<float>(2.0 * std::numbers::pi * 1200.0 / sampleRate);
    const float ws = static_cast<float>(2.0 * std::numbers::pi * 2200.0 / sampleRate);
    const float alpha = 1.0f - std::exp(-2.0f * std::numbers::pi_v<float> * 700.0f /
                                        static_cast<float>(sampleRate));
    const double spb = sampleRate / 1200.0;
    for (size_t i = 0; i < n; ++i) {
        const float s = samples[i];
        markI_ += alpha * (s * std::cos(markPh_) - markI_);
        markQ_ += alpha * (s * std::sin(markPh_) - markQ_);
        spaceI_ += alpha * (s * std::cos(spacePh_) - spaceI_);
        spaceQ_ += alpha * (s * std::sin(spacePh_) - spaceQ_);
        markPh_ += wm;
        spacePh_ += ws;
        const float mark = markI_ * markI_ + markQ_ * markQ_;
        const float space = spaceI_ * spaceI_ + spaceQ_ * spaceQ_;
        int tone = lastSampleTone_;
        if (mark > space * 1.08f) tone = 1;
        else if (space > mark * 1.08f) tone = 0;
        if (tone != lastSampleTone_) {
            // Bit edge: next decision lands in the middle of the following bit.
            baudPhase_ = spb * 0.5;
        }
        lastSampleTone_ = tone;
        baudPhase_ += 1.0;
        if (baudPhase_ >= spb) {
            baudPhase_ -= spb;
            consumeBit(tone);
        }
    }
}

std::string AprsDecoder::lastSummary() const {
    return frames_.empty() ? std::string() : frames_.back().summary;
}

}  // namespace nesdr
