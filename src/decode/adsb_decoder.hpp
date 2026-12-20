#pragma once

#include "util/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace nesdr {

struct AdsbMessage {
    uint32_t icao = 0;
    std::string callsign;
    int altitudeFt = 0;
    bool hasAltitude = false;
    std::string summary;
};

uint32_t modesCrc24(const uint8_t* msg, int nbytes);
std::vector<uint8_t> buildAdsbIdent(uint32_t icao, const std::string& callsign);
std::vector<Complex> modulateAdsb(const std::vector<uint8_t>& frame, double sampleRate, float amplitude = 0.8f);

class AdsbDecoder {
public:
    void reset();
    void pushIq(const Complex* iq, size_t n, double sampleRate);
    const std::vector<AdsbMessage>& messages() const { return messages_; }
    std::string lastSummary() const { return messages_.empty() ? std::string() : messages_.back().summary; }

private:
    bool tryFrame(const std::vector<float>& mag, size_t start, double fs, AdsbMessage& out);

    std::vector<AdsbMessage> messages_;
};

}  // namespace nesdr
