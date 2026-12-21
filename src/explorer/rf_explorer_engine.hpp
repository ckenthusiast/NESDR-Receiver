#pragma once

#include "explorer/rf_explorer_db.hpp"
#include "sdr/rtl_sdr_source.hpp"
#include "util/types.hpp"

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nesdr {

enum class RfRangePreset {
    FullNative,
    FullHf,
    HfShortwave,
    Vhf,
    Uhf,
    LBand,
    Custom
};

struct RfExplorerConfig {
    RfRangePreset preset = RfRangePreset::FullNative;
    double startHz = 24.0e6;
    double endHz = 1766.0e6;
    double sampleRate = 2.048e6;
    int fftSize = 4096;
    double usableFraction = 0.75;
    int dwellFrames = 16;
    float snrThresholdDb = 10.0f;
    bool continuous = true;
    int deviceIndex = 0;
    int ppm = 0;
    int overviewBins = 4096;
};

struct RfExplorerStatus {
    bool running = false;
    bool paused = false;
    bool holdsHardware = false;
    int sweepCount = 0;
    int hopIndex = 0;
    int hopCount = 0;
    double currentHz = 0.0;
    float progress = 0.0f;
    double elapsedSec = 0.0;
    std::string message;
};

struct RfHopSpectrum {
    double centerHz = 0.0;
    double sampleRate = 0.0;
    std::vector<float> db;
};

const char* rfRangePresetName(RfRangePreset preset);
void rfRangePresetBounds(RfRangePreset preset, double& startHz, double& endHz);
std::vector<double> rfHopCenters(double startHz, double endHz, double sampleRate, double usableFraction);

// Replace the centre DC spike with a linear interpolation of its neighbours.
void blankDcSpike(std::vector<float>& db, int halfWidth = 3);

// Cluster contiguous bins above the median noise floor. usableFraction keeps
// the centre of the hop and drops filter roll-off at the edges.
std::vector<RfDetection> clusterHop(const RfHopSpectrum& hop, float snrThresholdDb, double usableFraction);

class RfExplorerEngine {
public:
    RfExplorerEngine();
    ~RfExplorerEngine();

    RfExplorerEngine(const RfExplorerEngine&) = delete;
    RfExplorerEngine& operator=(const RfExplorerEngine&) = delete;

    RfExplorerDatabase& database() { return db_; }
    const RfExplorerDatabase& database() const { return db_; }

    void setConfig(const RfExplorerConfig& config);
    RfExplorerConfig config() const;

    // Opens the live NESDR only. Returns false and records no signals when the
    // dongle is missing or librtlsdr cannot open it.
    bool start();
    void pause();
    void resume();
    void stop();

    bool running() const { return running_.load(); }
    bool paused() const { return paused_.load(); }
    bool holdsHardware() const { return holdsHardware_.load(); }
    RfExplorerStatus status() const;

private:
    void worker();
    bool openDongle();
    void closeDongle();
    bool recoverDongle();
    bool tuneHop(double centerHz);
    bool captureHop(double centerHz, RfHopSpectrum& hop);
    void publish(const std::string& message);
    void checkpoint(bool force);
    int64_t nowUtc() const;

    RfExplorerDatabase db_;
    mutable std::mutex mu_;
    RfExplorerConfig config_{};
    RfExplorerStatus status_{};
    std::unique_ptr<RtlSdrSource> rtl_;
    std::thread worker_;
    std::atomic<bool> running_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> stop_{false};
    std::atomic<bool> holdsHardware_{false};
    std::chrono::steady_clock::time_point started_{};
    std::chrono::steady_clock::time_point lastSave_{};
};

}  // namespace nesdr
