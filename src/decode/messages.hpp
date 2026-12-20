#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nesdr {

struct DecodedMessage {
    std::string timestamp;
    double frequencyHz = 0.0;
    std::string protocol;  // RDS, CW, APRS, POCSAG, RTTY, ADS-B
    float snrDb = 0.0f;
    float strengthDb = -120.0f;
    std::string text;
};

std::string nowTimestamp();

}  // namespace nesdr
