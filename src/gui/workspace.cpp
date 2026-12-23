#include "gui/workspace.hpp"

namespace nesdr {

const char* workspaceId(Workspace workspace) {
    switch (workspace) {
        case Workspace::Am: return "AM";
        case Workspace::Sw: return "SW";
        case Workspace::Vhf: return "VHF";
        case Workspace::Uhf: return "UHF";
        case Workspace::Dab: return "DAB";
        case Workspace::Tv: return "TV";
        case Workspace::RfScanner: return "RF Scanner";
        case Workspace::Database: return "Database";
        case Workspace::Recordings: return "Recordings";
        case Workspace::Status: return "Status";
        case Workspace::Ham: return "HAM";
        case Workspace::Cb: return "CB";
        case Workspace::Fm:
        default: return "FM";
    }
}

const char* workspaceLabel(Workspace workspace) {
    switch (workspace) {
        case Workspace::Am: return "AM / MW / LW";
        case Workspace::Sw: return "SW";
        case Workspace::Vhf: return "VHF";
        case Workspace::Uhf: return "UHF";
        case Workspace::Dab: return "DAB / DAB+";
        case Workspace::Tv: return "TV";
        case Workspace::RfScanner: return "RF Scanner";
        case Workspace::Database: return "Database";
        case Workspace::Recordings: return "Recordings";
        case Workspace::Status: return "Status";
        case Workspace::Ham: return "HAM Radio";
        case Workspace::Cb: return "CB";
        case Workspace::Fm:
        default: return "FM";
    }
}

Workspace workspaceFromId(const std::string& id) {
    if (id == "AM" || id == "AM / MW / LW") return Workspace::Am;
    if (id == "SW") return Workspace::Sw;
    if (id == "VHF") return Workspace::Vhf;
    if (id == "UHF") return Workspace::Uhf;
    if (id == "DAB" || id == "DAB / DAB+") return Workspace::Dab;
    if (id == "TV") return Workspace::Tv;
    if (id == "RF Scanner") return Workspace::RfScanner;
    if (id == "Database") return Workspace::Database;
    if (id == "Recordings") return Workspace::Recordings;
    if (id == "Status") return Workspace::Status;
    if (id == "HAM" || id == "HAM Radio") return Workspace::Ham;
    if (id == "CB") return Workspace::Cb;
    return Workspace::Fm;
}

Workspace workspaceFromLegacyTab(int sidebarTab) {
    if (sidebarTab == 2) return Workspace::Dab;
    if (sidebarTab == 4) return Workspace::Tv;
    if (sidebarTab == 5) return Workspace::RfScanner;
    return Workspace::Fm;
}

bool workspaceIsPassive(Workspace workspace) {
    return workspace == Workspace::Database || workspace == Workspace::Recordings || workspace == Workspace::Status;
}

bool workspaceNeedsDongle(Workspace workspace) {
    return !workspaceIsPassive(workspace);
}

Workspace workspaceForListen(double frequencyHz, double bandwidthHz) {
    if (frequencyHz >= 87.5e6 && frequencyHz <= 108.0e6) return Workspace::Fm;
    if ((frequencyHz >= 148.0e3 && frequencyHz <= 283.0e3) || (frequencyHz >= 530.0e3 && frequencyHz <= 1700.0e3)) {
        return Workspace::Am;
    }
    if (frequencyHz >= 2.3e6 && frequencyHz <= 26.1e6) return Workspace::Sw;
    if (frequencyHz >= 174.0e6 && frequencyHz <= 240.0e6) {
        // A multi-megahertz carrier in Band III is more likely analogue TV than DAB.
        if (bandwidthHz >= 4.0e6) return Workspace::Tv;
        return Workspace::Dab;
    }
    if (frequencyHz >= 470.0e6 && frequencyHz <= 862.0e6) return Workspace::Tv;
    return Workspace::RfScanner;
}

}  // namespace nesdr
