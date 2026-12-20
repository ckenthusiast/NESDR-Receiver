#include "decode/rtty_decoder.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

namespace nesdr {

static const char* kLtrs = "\0E\nA SIU\rDRJNFCKTZLWHYPQOBG^MXV^";
static const char* kFigs = "\0 3\n- \a87\r$4',!:(5\")2#6019?&^./;^";

static int baudotOf(char c, bool& figs) {
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (c == ' ') return 0x04;
    if (c == '\n') return 0x02;
    if (c == '\r') return 0x08;
    for (int i = 0; i < 32; ++i) {
        if (!figs && kLtrs[i] == c && c != '^' && c != '\0') return i;
    }
    for (int i = 0; i < 32; ++i) {
        if (kFigs[i] == c && c != '^' && c != '\0') {
            figs = true;
            return i;
        }
    }
    for (int i = 0; i < 32; ++i) {
        if (kLtrs[i] == c && c != '^' && c != '\0') {
            figs = false;
            return i;
        }
    }
    return -1;
}

std::vector<float> encodeRtty(const std::string& text, double sampleRate, double markHz, double spaceHz,
                              float amplitude) {
    const double baud = 45.45;
    const double bitSec = 1.0 / baud;
    std::vector<int> bits;
    auto pushCode = [&](int code) {
        bits.push_back(0);  // start
        for (int i = 0; i < 5; ++i) bits.push_back((code >> i) & 1);
        bits.push_back(1);  // stop
        bits.push_back(1);
    };
    // idle mark
    for (int i = 0; i < 20; ++i) bits.push_back(1);
    bool figs = false;
    for (char c : text) {
        bool wantFigs = figs;
        const int code = baudotOf(c, wantFigs);
        if (code < 0) continue;
        if (wantFigs != figs) {
            pushCode(wantFigs ? 0x1B : 0x1F);
            figs = wantFigs;
        }
        pushCode(code);
    }
    for (int i = 0; i < 10; ++i) bits.push_back(1);

    std::vector<float> audio;
    double phase = 0.0;
    double t = 0.0;
    for (int bit : bits) {
        const double freq = bit ? markHz : spaceHz;
        const int n = std::max(1, static_cast<int>(std::lround((t + 1.0) * bitSec * sampleRate) -
                                                   std::lround(t * bitSec * sampleRate)));
        for (int i = 0; i < n; ++i) {
            audio.push_back(amplitude * static_cast<float>(std::sin(phase)));
            phase += 2.0 * std::numbers::pi * freq / sampleRate;
        }
        t += 1.0;
    }
    return audio;
}

void RttyDecoder::reset() {
    sampleRate_ = 0.0;
    markI_ = markQ_ = spaceI_ = spaceQ_ = 0;
    markPh_ = spacePh_ = 0;
    state_ = 0;
    timer_ = 0;
    bitIndex_ = 0;
    data_ = 0;
    figs_ = false;
    lastLevel_ = 1;
    text_.clear();
}

void RttyDecoder::consumeBit(int bit) {
    // handled by timed sampler
    (void)bit;
}

void RttyDecoder::pushAudio(const float* samples, size_t n, double sampleRate) {
    if (!samples || n == 0 || sampleRate <= 0.0) return;
    if (sampleRate_ != sampleRate) {
        reset();
        sampleRate_ = sampleRate;
    }
    const float wm = static_cast<float>(2.0 * std::numbers::pi * 2125.0 / sampleRate);
    const float ws = static_cast<float>(2.0 * std::numbers::pi * 2295.0 / sampleRate);
    // Slow quadrature low-pass: mark and space are only 170 Hz apart.
    const float alpha = 1.0f - std::exp(-2.0f * std::numbers::pi_v<float> * 55.0f /
                                        static_cast<float>(sampleRate));
    const double bitSec = 1.0 / 45.45;
    auto level = [&]() {
        const float mark = markI_ * markI_ + markQ_ * markQ_;
        const float space = spaceI_ * spaceI_ + spaceQ_ * spaceQ_;
        if (mark > space * 1.15f) lastLevel_ = 1;
        else if (space > mark * 1.15f) lastLevel_ = 0;
        return lastLevel_;
    };
    auto emit = [&]() {
        const int code = data_ & 0x1F;
        if (code == 0x1F) figs_ = false;
        else if (code == 0x1B) figs_ = true;
        else {
            const char ch = figs_ ? kFigs[code] : kLtrs[code];
            if (ch == '\r' || ch == '\n') {
                if (!text_.empty() && text_.back() != ' ') text_.push_back(' ');
            } else if (ch && ch != '^') {
                text_.push_back(ch);
            }
        }
    };
    for (size_t i = 0; i < n; ++i) {
        const float s = samples[i];
        markI_ += alpha * (s * std::cos(markPh_) - markI_);
        markQ_ += alpha * (s * std::sin(markPh_) - markQ_);
        spaceI_ += alpha * (s * std::cos(spacePh_) - spaceI_);
        spaceQ_ += alpha * (s * std::sin(spacePh_) - spaceQ_);
        markPh_ += wm;
        spacePh_ += ws;
        const double dt = 1.0 / sampleRate;
        const int lvl = level();
        if (state_ == 0) {
            if (lvl == 0) {
                state_ = 1;
                timer_ = bitSec * 1.5;  // centre of the first data bit
                bitIndex_ = 0;
                data_ = 0;
            }
        } else if (state_ == 2) {
            if (lvl == 1) state_ = 0;
        } else {
            timer_ -= dt;
            if (timer_ <= 0.0) {
                if (bitIndex_ < 5) {
                    if (lvl) data_ |= 1 << bitIndex_;
                    ++bitIndex_;
                    timer_ += bitSec;
                } else {
                    if (lvl == 1) emit();  // stop bit must be mark
                    state_ = lvl == 1 ? 0 : 2;
                    timer_ = 0.0;
                }
            }
        }
    }
}

}  // namespace nesdr
