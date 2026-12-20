#pragma once

#include "util/types.hpp"

#include <string>
#include <vector>

namespace nesdr {

enum class Region {
    UkEu,
    UsNa,
    All
};

inline const char* regionName(Region r) {
    switch (r) {
        case Region::UkEu: return "UK / EU";
        case Region::UsNa: return "US / NA";
        case Region::All: return "All";
    }
    return "UK / EU";
}

inline Region regionFromName(const std::string& s) {
    if (s == "US / NA" || s == "us" || s == "US") return Region::UsNa;
    if (s == "All" || s == "all") return Region::All;
    return Region::UkEu;
}

struct BandPlan {
    std::string id;
    std::string name;
    Region region = Region::All;
    double startHz = 0.0;
    double endHz = 0.0;
    double stepHz = 0.0;
    DemodMode mode = DemodMode::NFM;
    float bandwidthHz = 12500.0f;
    float deemphasisUs = 50.0f;
    DirectSampling direct = DirectSampling::Disabled;
    bool fmGrid = false;
    double fmGridOriginHz = 0.0;
};

struct StandardChannel {
    std::string id;
    std::string label;
    std::string name;
    std::string group;
    Region region = Region::All;
    double frequencyHz = 0.0;
    DemodMode mode = DemodMode::NFM;
    float bandwidthHz = 12500.0f;
};

const std::vector<BandPlan>& allBandPlans();
std::vector<BandPlan> bandPlansFor(Region region);
const BandPlan* findBandPlan(const std::string& id);
const BandPlan* bandForFrequency(double hz, Region region);

const std::vector<StandardChannel>& allStandardChannels();
std::vector<StandardChannel> standardChannelsFor(Region region);

double snapToBandGrid(const BandPlan& band, double hz);
double snapFrequency(double hz, Region region);
float defaultDeemphasisUs(Region region);

}  // namespace nesdr
