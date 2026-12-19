#include "scanner/scanner.hpp"

#include <algorithm>
#include <cmath>

namespace nesdr {

float estimateSnrDb(float channelPowerDb, float noiseDb) {
    return channelPowerDb - noiseDb;
}

void Scanner::configure(const ScannerConfig& cfg) {
    cfg_ = cfg;
    if (cfg_.endHz < cfg_.startHz) {
        std::swap(cfg_.endHz, cfg_.startHz);
    }
    cfg_.stepHz = std::max(1.0, cfg_.stepHz);
    currentHz_ = cfg_.startHz;
}

void Scanner::start() {
    currentHz_ = cfg_.startHz;
    state_ = ScannerState::Tuning;
    stateEntered_ = 0.0;
}

void Scanner::stop() {
    state_ = ScannerState::Idle;
}

void Scanner::resume() {
    if (state_ == ScannerState::Paused) {
        currentHz_ = nextFrequency(currentHz_);
        state_ = ScannerState::Tuning;
    }
}

void Scanner::addLockout(double hz, double) {
    if (!isLockedOut(hz)) {
        lockouts_.push_back(hz);
    }
}

void Scanner::removeLockout(double hz, double toleranceHz) {
    lockouts_.erase(std::remove_if(lockouts_.begin(), lockouts_.end(),
                                   [&](double v) { return std::abs(v - hz) <= toleranceHz; }),
                    lockouts_.end());
}

void Scanner::clearLockouts() {
    lockouts_.clear();
}

bool Scanner::isLockedOut(double hz) const {
    for (double v : lockouts_) {
        if (std::abs(v - hz) <= std::max(1000.0, cfg_.stepHz * 0.4)) {
            return true;
        }
    }
    return false;
}

double Scanner::nextFrequency(double hz) const {
    double next = hz + cfg_.stepHz;
    if (next > cfg_.endHz + 0.5) {
        next = cfg_.startHz;
    }
    int guard = 0;
    while (isLockedOut(next) && guard++ < 100000) {
        next += cfg_.stepHz;
        if (next > cfg_.endHz + 0.5) {
            next = cfg_.startHz;
        }
    }
    return next;
}

void Scanner::remember(double hz, float snr, float power) {
    for (auto& d : discovered_) {
        if (std::abs(d.frequencyHz - hz) <= cfg_.stepHz * 0.5) {
            if (snr > d.snrDb) {
                d.snrDb = snr;
                d.powerDb = power;
            }
            return;
        }
    }
    discovered_.push_back({hz, snr, power, cfg_.mode});
}

double Scanner::tick(double nowSec, float channelPowerDb, float noiseDb) {
    if (state_ == ScannerState::Idle) {
        return currentHz_;
    }
    if (stateEntered_ == 0.0) {
        stateEntered_ = nowSec;
    }

    if (state_ == ScannerState::Tuning) {
        state_ = ScannerState::Measuring;
        stateEntered_ = nowSec;
        return currentHz_;
    }

    if (state_ == ScannerState::Measuring) {
        // Allow a short settle before trusting the measurement.
        if (nowSec - stateEntered_ < 0.05) {
            return currentHz_;
        }
        const float snr = estimateSnrDb(channelPowerDb, noiseDb);
        if (!isLockedOut(currentHz_) && snr >= cfg_.snrThresholdDb) {
            remember(currentHz_, snr, channelPowerDb);
            if (cfg_.pauseOnActivity) {
                state_ = ScannerState::Paused;
            } else {
                state_ = ScannerState::Dwelling;
            }
            stateEntered_ = nowSec;
            return currentHz_;
        }
        currentHz_ = nextFrequency(currentHz_);
        state_ = ScannerState::Tuning;
        stateEntered_ = nowSec;
        return currentHz_;
    }

    if (state_ == ScannerState::Dwelling) {
        if (nowSec - stateEntered_ >= cfg_.dwellSec) {
            currentHz_ = nextFrequency(currentHz_);
            state_ = ScannerState::Tuning;
            stateEntered_ = nowSec;
        }
        return currentHz_;
    }

    return currentHz_;
}

std::vector<DiscoveredSignal> Scanner::searchSweep(const ScannerConfig& cfg,
                                                   const std::vector<double>& freqs,
                                                   const std::vector<float>& powerDb,
                                                   float noiseDb) {
    std::vector<DiscoveredSignal> found;
    const size_t n = std::min(freqs.size(), powerDb.size());
    for (size_t i = 0; i < n; ++i) {
        const float snr = estimateSnrDb(powerDb[i], noiseDb);
        if (snr >= cfg.snrThresholdDb) {
            found.push_back({freqs[i], snr, powerDb[i], cfg.mode});
        }
    }
    return found;
}

}  // namespace nesdr
