#pragma once

#include <string>
#include <vector>

namespace nesdr {

struct DabBlock {
    const char* name;
    int frequencyHz;
    bool ukPreferred;
};

const std::vector<DabBlock>& dabBandIII();
const DabBlock* findDabBlock(const std::string& name);
const DabBlock* findDabBlockByFrequency(double hz, double toleranceHz = 80000.0);
bool dabBlockIsUkPreferred(const std::string& name);

}  // namespace nesdr
