#pragma once

#include <string>

namespace nesdr {

enum class Workspace {
    Fm = 0,
    Am = 1,
    Sw = 2,
    Vhf = 3,
    Uhf = 4,
    Dab = 5,
    Tv = 6,
    RfScanner = 7,
    Database = 8,
    Recordings = 9,
    Status = 10,
    Ham = 11,
    Cb = 12
};

constexpr int kWorkspaceCount = 13;

const char* workspaceId(Workspace workspace);
const char* workspaceLabel(Workspace workspace);
Workspace workspaceFromId(const std::string& id);
Workspace workspaceFromLegacyTab(int sidebarTab);
bool workspaceIsPassive(Workspace workspace);
bool workspaceNeedsDongle(Workspace workspace);

// Choose the listening workspace for a discovered signal.
// Broadcast bands route to FM, AM / MW / LW, SW, DAB / DAB+, or TV.
// Utility and unknown signals route to RF Scanner live VFO.
Workspace workspaceForListen(double frequencyHz, double bandwidthHz = 0.0);

}  // namespace nesdr
