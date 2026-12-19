#pragma once

#include "scanner/band_presets.hpp"
#include "util/types.hpp"

#include <string>
#include <vector>

namespace nesdr {

struct ScannerConfig {
    double startHz = 88.0e6;
    double endHz = 108.0e6;
    double stepHz = 100.0e3;
    float snrThresholdDb = 12.0f;
    double dwellSec = 0.25;
    bool pauseOnActivity = true;
    DemodMode mode = DemodMode::WFM;
};

struct DiscoveredSignal {
    double frequencyHz = 0.0;
    float snrDb = 0.0f;
    float powerDb = 0.0f;
    DemodMode mode = DemodMode::WFM;
};

enum class ScannerState {
    Idle,
    Tuning,
    Measuring,
    Dwelling,
    Paused
};

class Scanner {
public:
    void configure(const ScannerConfig& cfg);
    const ScannerConfig& config() const { return cfg_; }

    void start();
    void stop();
    void resume();
    bool running() const { return state_ != ScannerState::Idle; }
    ScannerState state() const { return state_; }

    void addLockout(double hz, double toleranceHz = 1000.0);
    void removeLockout(double hz, double toleranceHz = 1000.0);
    void clearLockouts();
    bool isLockedOut(double hz) const;
    const std::vector<double>& lockouts() const { return lockouts_; }

    // Advance the scanner. `nowSec` is a monotonic clock. Returns the frequency
    // the radio should be tuned to. `channelPowerDb` and `noiseDb` are measured
    // by the caller at the current frequency.
    double tick(double nowSec, float channelPowerDb, float noiseDb);

    double currentFrequency() const { return currentHz_; }
    const std::vector<DiscoveredSignal>& discovered() const { return discovered_; }
    void clearDiscovered() { discovered_.clear(); }

    // Offline helper used by tests: evaluate a list of candidate powers.
    static std::vector<DiscoveredSignal> searchSweep(const ScannerConfig& cfg,
                                                     const std::vector<double>& freqs,
                                                     const std::vector<float>& powerDb,
                                                     float noiseDb);

private:
    void remember(double hz, float snr, float power);
    double nextFrequency(double hz) const;

    ScannerConfig cfg_{};
    ScannerState state_ = ScannerState::Idle;
    double currentHz_ = 88.0e6;
    double stateEntered_ = 0.0;
    std::vector<double> lockouts_;
    std::vector<DiscoveredSignal> discovered_;
};

float estimateSnrDb(float channelPowerDb, float noiseDb);

}  // namespace nesdr
