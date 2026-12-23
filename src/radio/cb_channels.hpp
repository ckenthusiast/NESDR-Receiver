#pragma once

#include "radio/band_plan.hpp"
#include "util/types.hpp"

#include <string>
#include <vector>

namespace nesdr {

enum class CbPlan {
    Cept = 0,  // CEPT / EU / US 40-channel plan, 26.965-27.405 MHz
    Uk81 = 1   // Older UK 27/81 plan, 27.60125-27.99125 MHz
};

struct CbChannel {
    int number = 1;
    double frequencyHz = 0.0;
    std::string note;
};

const char* cbPlanId(CbPlan plan);
const char* cbPlanLabel(CbPlan plan, Region region);
CbPlan cbPlanFromId(const std::string& id, Region region);
std::vector<CbPlan> cbPlansFor(Region region);
CbPlan defaultCbPlan(Region region);

std::vector<CbChannel> cbChannels(CbPlan plan);
const CbChannel* findCbChannel(const std::vector<CbChannel>& channels, int number);
const CbChannel* cbChannelForFrequency(const std::vector<CbChannel>& channels, double hz, double toleranceHz = 1500.0);

DemodMode defaultCbMode(Region region);
float defaultCbBandwidth(DemodMode mode, Region region);
bool cbModeAllowed(DemodMode mode);
const char* cbModeLabel(DemodMode mode);
DemodMode cbModeFromLabel(const std::string& label);

}  // namespace nesdr
