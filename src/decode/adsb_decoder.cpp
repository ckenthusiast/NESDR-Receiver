#include "decode/adsb_decoder.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nesdr {

uint32_t modesCrc24(const uint8_t* msg, int nbytes) {
    uint32_t crc = 0;
    for (int i = 0; i < nbytes; ++i) {
        crc ^= static_cast<uint32_t>(msg[i]) << 16;
        for (int b = 0; b < 8; ++b) {
            crc <<= 1;
            if (crc & 0x1000000u) crc ^= 0x1FFF409u;
        }
    }
    return crc & 0xFFFFFFu;
}

static int callsignIndex(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A' + 1;
    if (c >= 'a' && c <= 'z') return c - 'a' + 1;
    if (c >= '0' && c <= '9') return c - '0' + 48;
    if (c == ' ') return 32;
    return 32;
}

static char callsignChar(int v) {
    static const char* kMap = "#ABCDEFGHIJKLMNOPQRSTUVWXYZ##### ###############0123456789######";
    if (v < 0 || v > 63) return ' ';
    return kMap[v];
}

std::vector<uint8_t> buildAdsbIdent(uint32_t icao, const std::string& callsign) {
    std::vector<uint8_t> msg(14, 0);
    msg[0] = 0x8D;  // DF17, CA 5
    msg[1] = static_cast<uint8_t>((icao >> 16) & 0xFF);
    msg[2] = static_cast<uint8_t>((icao >> 8) & 0xFF);
    msg[3] = static_cast<uint8_t>(icao & 0xFF);
    // ME: TC=4, CA=0, then 8 chars * 6 bits
    uint64_t me = (4ull << 51);
    std::string cs = callsign;
    while (cs.size() < 8) cs.push_back(' ');
    for (int i = 0; i < 8; ++i) {
        me |= static_cast<uint64_t>(callsignIndex(cs[static_cast<size_t>(i)]) & 0x3F) << (45 - i * 6);
    }
    for (int i = 0; i < 7; ++i) {
        msg[4 + i] = static_cast<uint8_t>((me >> (48 - i * 8)) & 0xFF);
    }
    const uint32_t crc = modesCrc24(msg.data(), 11);
    msg[11] = static_cast<uint8_t>((crc >> 16) & 0xFF);
    msg[12] = static_cast<uint8_t>((crc >> 8) & 0xFF);
    msg[13] = static_cast<uint8_t>(crc & 0xFF);
    return msg;
}

std::vector<Complex> modulateAdsb(const std::vector<uint8_t>& frame, double sampleRate, float amplitude) {
    const double sps = sampleRate / 1.0e6;  // samples per microsecond
    const int preUs = 8;
    const int bits = static_cast<int>(frame.size() * 8);
    const int totalUs = preUs + bits;
    const int n = static_cast<int>(std::ceil(totalUs * sps)) + 4;
    std::vector<Complex> iq(static_cast<size_t>(n), Complex(0.02f, 0.0f));
    auto pulse = [&](double tUs) {
        int a = static_cast<int>(std::floor(tUs * sps + 1e-9));
        int b = static_cast<int>(std::floor((tUs + 0.5) * sps + 1e-9));
        if (b <= a) b = a + 1;
        for (int i = a; i < b && i < n; ++i) {
            if (i >= 0) iq[static_cast<size_t>(i)] = Complex(amplitude, 0.0f);
        }
    };
    pulse(0.0);
    pulse(1.0);
    pulse(3.5);
    pulse(4.5);
    for (int bit = 0; bit < bits; ++bit) {
        const int byte = bit / 8;
        const int bi = 7 - (bit % 8);
        const int v = (frame[static_cast<size_t>(byte)] >> bi) & 1;
        const double t = preUs + bit;
        pulse(v ? t : t + 0.5);
    }
    return iq;
}

void AdsbDecoder::reset() { messages_.clear(); }

bool AdsbDecoder::tryFrame(const std::vector<float>& mag, size_t start, double fs, AdsbMessage& out) {
    const double sps = fs / 1.0e6;
    auto energy = [&](double t0, double t1) {
        int a = static_cast<int>(start) + static_cast<int>(std::floor(t0 * sps + 1e-9));
        int b = static_cast<int>(start) + static_cast<int>(std::floor(t1 * sps + 1e-9));
        if (b <= a) b = a + 1;
        if (a < 0) a = 0;
        float peak = 0.0f;
        for (int i = a; i < b && i < static_cast<int>(mag.size()); ++i) {
            peak = std::max(peak, mag[static_cast<size_t>(i)]);
        }
        return peak;
    };
    // preamble peaks occupy the first half of 0, 1, 3.5 and 4.5 us
    const float p0 = energy(0.0, 0.5);
    const float p1 = energy(1.0, 1.5);
    const float p2 = energy(3.5, 4.0);
    const float p3 = energy(4.5, 5.0);
    const float quiet = 0.25f * (energy(0.5, 1.0) + energy(2.0, 2.5) + energy(5.0, 5.5) + energy(6.5, 7.0));
    const float peak = 0.25f * (p0 + p1 + p2 + p3);
    if (peak < quiet * 1.8f || peak < 0.05f) return false;

    uint8_t frame[14] = {};
    for (int bit = 0; bit < 112; ++bit) {
        const double t = 8.0 + bit;
        const float a = energy(t, t + 0.5);
        const float b = energy(t + 0.5, t + 1.0);
        const int v = a > b ? 1 : 0;
        frame[bit / 8] |= static_cast<uint8_t>(v << (7 - (bit % 8)));
    }
    if ((frame[0] >> 3) != 17) return false;
    if (modesCrc24(frame, 11) != ((static_cast<uint32_t>(frame[11]) << 16) | (static_cast<uint32_t>(frame[12]) << 8) |
                                  frame[13])) {
        return false;
    }
    out.icao = (static_cast<uint32_t>(frame[1]) << 16) | (static_cast<uint32_t>(frame[2]) << 8) | frame[3];
    const int tc = frame[4] >> 3;
    if (tc >= 1 && tc <= 4) {
        uint64_t me = 0;
        for (int i = 0; i < 7; ++i) me = (me << 8) | frame[4 + i];
        std::string cs;
        for (int i = 0; i < 8; ++i) {
            const int v = static_cast<int>((me >> (45 - i * 6)) & 0x3F);
            cs.push_back(callsignChar(v));
        }
        while (!cs.empty() && cs.back() == ' ') cs.pop_back();
        out.callsign = cs;
    } else if (tc >= 9 && tc <= 18) {
        const int altCode = ((frame[5] & 0x0F) << 8) | frame[6];
        // 25 ft encoding when Q bit set
        if (altCode & 0x10) {
            const int n = ((altCode & 0x0FE0) >> 1) | (altCode & 0x0F);
            out.altitudeFt = n * 25 - 1000;
            out.hasAltitude = true;
        }
    }
    char hex[16];
    std::snprintf(hex, sizeof(hex), "%06X", out.icao);
    out.summary = std::string(hex);
    if (!out.callsign.empty()) out.summary += " " + out.callsign;
    if (out.hasAltitude) out.summary += " " + std::to_string(out.altitudeFt) + " ft";
    return true;
}

void AdsbDecoder::pushIq(const Complex* iq, size_t n, double sampleRate) {
    if (!iq || n < 64 || sampleRate < 1.5e6) return;
    std::vector<float> mag(n);
    for (size_t i = 0; i < n; ++i) mag[i] = std::abs(iq[i]);
    const double sps = sampleRate / 1.0e6;
    const size_t frameSamples = static_cast<size_t>(std::ceil(120.0 * sps));
    if (n < frameSamples) return;
    for (size_t i = 0; i + frameSamples <= n; ++i) {
        AdsbMessage msg;
        if (tryFrame(mag, i, sampleRate, msg)) {
            messages_.push_back(msg);
            if (messages_.size() > 32) messages_.erase(messages_.begin());
            i += frameSamples;
        }
    }
}

}  // namespace nesdr
