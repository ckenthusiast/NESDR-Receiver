#pragma once

#include "gui/workspace.hpp"
#include "radio/band_plan.hpp"
#include "util/types.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace nesdr {

struct SessionSettings {
    double frequencyHz = 100.2e6;
    DemodMode mode = DemodMode::WFM;
    float bandwidthHz = 150000.0f;
    float volume = 0.7f;
    float squelchDb = -55.0f;
    bool squelchEnabled = true;
    bool mute = false;
    float deemphasisUs = 50.0f;
    Region region = Region::UkEu;
    std::string bandId = "eu-fm";
    int sidebarTab = 0;  // Legacy tab index, kept so older sessions still load.
    Workspace workspace = Workspace::Fm;
    std::string dabService;
    std::string tvChannel;
    std::string cbPlan = "cept";
    int cbChannel = 19;
    DemodMode cbMode = DemodMode::WFM;  // WFM means no CB mode has been saved yet.
    float cbBandwidthHz = 0.0f;
    bool drawerOpen = true;
    int drawerTab = 1;  // 0 scan, 1 bookmarks, 2 recordings
    float drawerHeight = 220.0f;
    float sidebarWidth = 360.0f;
    bool gainAuto = true;
    bool rtlAgc = false;
    float gainDb = 29.7f;
    int ppm = 0;
    double sampleRate = 2.4e6;
    DirectSampling directSampling = DirectSampling::Disabled;
    bool offsetTuning = false;
    std::vector<double> lockouts;
    std::string recordingsPath;
    int windowW = 1440;
    int windowH = 900;
    float seekSnrDb = 10.0f;
    int fftSize = 4096;
};

std::filesystem::path sessionConfigPath();
bool loadSession(const std::filesystem::path& path, SessionSettings& out);
bool saveSession(const std::filesystem::path& path, const SessionSettings& s);

}  // namespace nesdr
