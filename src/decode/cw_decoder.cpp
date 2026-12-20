#include "decode/cw_decoder.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>
#include <unordered_map>

namespace nesdr {

static const std::unordered_map<std::string, char>& morseTable() {
    static const std::unordered_map<std::string, char> kTable = {
        {".-", 'A'},    {"-...", 'B'},  {"-.-.", 'C'},  {"-..", 'D'},   {".", 'E'},     {"..-.", 'F'},
        {"--.", 'G'},   {"....", 'H'},  {"..", 'I'},    {".---", 'J'},  {"-.-", 'K'},   {".-..", 'L'},
        {"--", 'M'},    {"-.", 'N'},    {"---", 'O'},   {".--.", 'P'},  {"--.-", 'Q'},  {".-.", 'R'},
        {"...", 'S'},   {"-", 'T'},     {"..-", 'U'},   {"...-", 'V'},  {".--", 'W'},   {"-..-", 'X'},
        {"-.--", 'Y'},  {"--..", 'Z'},  {"-----", '0'}, {".----", '1'}, {"..---", '2'}, {"...--", '3'},
        {"....-", '4'}, {".....", '5'}, {"-....", '6'}, {"--...", '7'}, {"---..", '8'}, {"----.", '9'},
        {".-.-.-", '.'},{ "--..--", ','}, {"..--..", '?'}, {"-..-.", '/'},
    };
    return kTable;
}

static std::string morseOf(char c) {
    c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (const auto& kv : morseTable()) {
        if (kv.second == c) return kv.first;
    }
    return {};
}

std::vector<float> encodeMorse(const std::string& text, double sampleRate, double wpm, double toneHz,
                               float amplitude) {
    const double dit = 1.2 / std::max(5.0, wpm);
    std::vector<float> out;
    auto append = [&](double seconds, bool on) {
        const int n = std::max(1, static_cast<int>(std::lround(seconds * sampleRate)));
        const size_t start = out.size();
        out.resize(start + static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            const double t = static_cast<double>(start + static_cast<size_t>(i)) / sampleRate;
            out[start + static_cast<size_t>(i)] =
                on ? amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * toneHz * t)) : 0.0f;
        }
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c == ' ') {
            append(dit * 4.0, false);  // already emitted 3 dit gap after previous letter; add 4 more => 7
            continue;
        }
        const std::string code = morseOf(c);
        for (size_t k = 0; k < code.size(); ++k) {
            append(code[k] == '.' ? dit : dit * 3.0, true);
            if (k + 1 < code.size()) append(dit, false);
        }
        append(dit * 3.0, false);
    }
    append(dit * 4.0, false);
    return out;
}

void CwDecoder::reset() {
    sampleRate_ = 0.0;
    env_ = 0.0f;
    peak_ = 0.05f;
    floor_ = 0.001f;
    keyed_ = false;
    markSec_ = 0.0;
    gapSec_ = 0.0;
    ditSec_ = 0.06;
    wpm_ = 20.0f;
    symbol_.clear();
    text_.clear();
    tonePhase_ = 0.0f;
    i_ = q_ = 0.0f;
}

void CwDecoder::flushSymbol() {
    if (symbol_.empty()) return;
    const auto it = morseTable().find(symbol_);
    text_.push_back(it == morseTable().end() ? '?' : it->second);
    symbol_.clear();
}

void CwDecoder::onMark(double seconds) {
    if (seconds < ditSec_ * 0.35) return;
    if (seconds < ditSec_ * 2.0) {
        symbol_.push_back('.');
        ditSec_ = 0.8 * ditSec_ + 0.2 * seconds;
    } else {
        symbol_.push_back('-');
        ditSec_ = 0.85 * ditSec_ + 0.15 * (seconds / 3.0);
    }
    ditSec_ = std::clamp(ditSec_, 0.03, 0.20);
    wpm_ = static_cast<float>(1.2 / ditSec_);
}

void CwDecoder::onGap(double seconds) {
    if (seconds >= ditSec_ * 2.2) flushSymbol();
    if (seconds >= ditSec_ * 5.5) {
        if (!text_.empty() && text_.back() != ' ') text_.push_back(' ');
    }
}

void CwDecoder::pushAudio(const float* samples, size_t n, double sampleRate) {
    if (!samples || n == 0 || sampleRate <= 0.0) return;
    if (sampleRate_ != sampleRate) {
        reset();
        sampleRate_ = sampleRate;
    }
    const float w = static_cast<float>(2.0 * std::numbers::pi * 700.0 / sampleRate);
    const float alpha = static_cast<float>(1.0 - std::exp(-2.0 * std::numbers::pi * 80.0 / sampleRate));
    for (size_t i = 0; i < n; ++i) {
        i_ += alpha * (samples[i] * std::cos(tonePhase_) - i_);
        q_ += alpha * (samples[i] * std::sin(tonePhase_) - q_);
        tonePhase_ += w;
        if (tonePhase_ > 2.0f * std::numbers::pi_v<float>) tonePhase_ -= 2.0f * std::numbers::pi_v<float>;
        const float mag = std::sqrt(i_ * i_ + q_ * q_);
        env_ += 0.15f * (mag - env_);
        if (env_ > peak_) peak_ = env_;
        else peak_ *= 0.9995f;
        if (env_ < floor_) floor_ = env_;
        else floor_ += 0.0004f * (env_ - floor_);
        const float thresh = floor_ + 0.45f * std::max(0.01f, peak_ - floor_);
        const bool on = env_ > thresh && peak_ > 0.02f;
        const double dt = 1.0 / sampleRate;
        if (on) {
            if (!keyed_) {
                if (gapSec_ > 0.0) onGap(gapSec_);
                gapSec_ = 0.0;
                keyed_ = true;
                markSec_ = 0.0;
            }
            markSec_ += dt;
        } else {
            if (keyed_) {
                onMark(markSec_);
                keyed_ = false;
                markSec_ = 0.0;
                gapSec_ = 0.0;
            }
            gapSec_ += dt;
            if (gapSec_ > ditSec_ * 2.4 && !symbol_.empty()) {
                flushSymbol();
            }
            if (gapSec_ > ditSec_ * 6.0 && !text_.empty() && text_.back() != ' ') {
                text_.push_back(' ');
            }
        }
    }
}

}  // namespace nesdr
