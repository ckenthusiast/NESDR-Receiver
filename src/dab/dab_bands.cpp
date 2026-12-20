#include "dab/dab_bands.hpp"

#include <cmath>

namespace nesdr {

const std::vector<DabBlock>& dabBandIII() {
    // Band III Mode I centre frequencies, matching welle.io channels.cpp.
    // UK national and local multiplexes sit on 7D and 8A through 12D.
    static const std::vector<DabBlock> kBlocks = {
        {"5A", 174928000, false},  {"5B", 176640000, false},  {"5C", 178352000, false},
        {"5D", 180064000, false},  {"6A", 181936000, false},  {"6B", 183648000, false},
        {"6C", 185360000, false},  {"6D", 187072000, false},  {"7A", 188928000, false},
        {"7B", 190640000, false},  {"7C", 192352000, false},  {"7D", 194064000, true},
        {"8A", 195936000, true},   {"8B", 197648000, true},   {"8C", 199360000, true},
        {"8D", 201072000, true},   {"9A", 202928000, true},   {"9B", 204640000, true},
        {"9C", 206352000, true},   {"9D", 208064000, true},   {"10A", 209936000, true},
        {"10B", 211648000, true},  {"10C", 213360000, true},  {"10D", 215072000, true},
        {"11A", 216928000, true},  {"11B", 218640000, true},  {"11C", 220352000, true},
        {"11D", 222064000, true},  {"12A", 223936000, true},  {"12B", 225648000, true},
        {"12C", 227360000, true},  {"12D", 229072000, true},  {"13A", 230784000, false},
        {"13B", 232496000, false}, {"13C", 234208000, false}, {"13D", 235776000, false},
        {"13E", 237488000, false}, {"13F", 239200000, false},
    };
    return kBlocks;
}

const DabBlock* findDabBlock(const std::string& name) {
    for (const auto& b : dabBandIII()) {
        if (name == b.name) return &b;
    }
    return nullptr;
}

const DabBlock* findDabBlockByFrequency(double hz, double toleranceHz) {
    const DabBlock* best = nullptr;
    double bestDiff = toleranceHz;
    for (const auto& b : dabBandIII()) {
        const double diff = std::fabs(static_cast<double>(b.frequencyHz) - hz);
        if (diff <= bestDiff) {
            bestDiff = diff;
            best = &b;
        }
    }
    return best;
}

bool dabBlockIsUkPreferred(const std::string& name) {
    const DabBlock* b = findDabBlock(name);
    return b && b->ukPreferred;
}

}  // namespace nesdr
