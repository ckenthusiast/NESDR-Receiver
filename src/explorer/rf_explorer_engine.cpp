#include "explorer/rf_explorer_engine.hpp"

#include "dsp/fft.hpp"
#include "scanner/signal_class.hpp"
#include "sdr/device_manager.hpp"

#include <algorithm>
#include <cmath>

namespace nesdr {
namespace {

float medianOf(std::vector<float> values) {
    if (values.empty()) return -120.0f;
    const size_t mid = values.size() / 2;
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(mid), values.end());
    return values[mid];
}

std::string shapeFor(double bandwidthHz, float peakDb, float meanDb, float frameDuty) {
    if (frameDuty > 0.05f && frameDuty < 0.70f) return "Intermittent Pulse";
    if (bandwidthHz < 2500.0) return "Narrowband Carrier";
    if (bandwidthHz < 20000.0) return "FM Voice / NFM";
    if (bandwidthHz >= 80000.0 && bandwidthHz <= 250000.0) return "Wideband Broadcast";
    if (bandwidthHz > 250000.0) return "Wideband Data";
    if (peakDb - meanDb < 6.0f) return "Digital / Burst";
    return "Digital / Burst";
}

}  // namespace

const char* rfRangePresetName(RfRangePreset preset) {
    switch (preset) {
        case RfRangePreset::FullHf: return "Full + HF (0.5 – 1766 MHz)";
        case RfRangePreset::HfShortwave: return "HF Shortwave (0.5 – 24 MHz)";
        case RfRangePreset::Vhf: return "VHF (30 – 300 MHz)";
        case RfRangePreset::Uhf: return "UHF (300 – 1000 MHz)";
        case RfRangePreset::LBand: return "L-Band (1000 – 1766 MHz)";
        case RfRangePreset::Custom: return "Custom MHz range";
        case RfRangePreset::FullNative:
        default: return "Full Native (24 – 1766 MHz)";
    }
}

void rfRangePresetBounds(RfRangePreset preset, double& startHz, double& endHz) {
    switch (preset) {
        case RfRangePreset::FullHf:
            startHz = 0.5e6;
            endHz = 1766.0e6;
            break;
        case RfRangePreset::HfShortwave:
            startHz = 0.5e6;
            endHz = 24.0e6;
            break;
        case RfRangePreset::Vhf:
            startHz = 30.0e6;
            endHz = 300.0e6;
            break;
        case RfRangePreset::Uhf:
            startHz = 300.0e6;
            endHz = 1000.0e6;
            break;
        case RfRangePreset::LBand:
            startHz = 1000.0e6;
            endHz = 1766.0e6;
            break;
        case RfRangePreset::Custom:
            break;
        case RfRangePreset::FullNative:
        default:
            startHz = 24.0e6;
            endHz = 1766.0e6;
            break;
    }
}

std::vector<double> rfHopCenters(double startHz, double endHz, double sampleRate, double usableFraction) {
    std::vector<double> hops;
    if (endHz <= startHz || sampleRate <= 0.0) return hops;
    usableFraction = std::clamp(usableFraction, 0.40, 0.95);
    const double span = sampleRate * usableFraction;
    double center = startHz + span * 0.5;
    const double last = endHz - span * 0.5;
    if (center > last) {
        hops.push_back(0.5 * (startHz + endHz));
        return hops;
    }
    while (center <= last + 1.0) {
        hops.push_back(center);
        center += span;
    }
    if (hops.empty() || hops.back() < last - 1.0) hops.push_back(last);
    return hops;
}

void blankDcSpike(std::vector<float>& db, int halfWidth) {
    if (db.size() < 8) return;
    halfWidth = std::clamp(halfWidth, 1, 8);
    const int n = static_cast<int>(db.size());
    const int dc = n / 2;
    const int left = std::max(0, dc - halfWidth - 1);
    const int right = std::min(n - 1, dc + halfWidth + 1);
    const float a = db[static_cast<size_t>(left)];
    const float b = db[static_cast<size_t>(right)];
    const int span = right - left;
    for (int i = dc - halfWidth; i <= dc + halfWidth; ++i) {
        if (i < 0 || i >= n) continue;
        const float t = span > 0 ? static_cast<float>(i - left) / static_cast<float>(span) : 0.5f;
        db[static_cast<size_t>(i)] = a + (b - a) * t;
    }
}

std::vector<RfDetection> clusterHop(const RfHopSpectrum& hop, float snrThresholdDb, double usableFraction) {
    std::vector<RfDetection> out;
    const int n = static_cast<int>(hop.db.size());
    if (n < 16 || hop.sampleRate <= 0.0) return out;
    usableFraction = std::clamp(usableFraction, 0.40, 0.95);
    const int margin = static_cast<int>(std::lround((1.0 - usableFraction) * 0.5 * n));
    const int begin = std::clamp(margin, 0, n - 1);
    const int end = std::clamp(n - margin, begin + 1, n);
    const double binHz = hop.sampleRate / static_cast<double>(n);

    std::vector<float> usable;
    usable.reserve(static_cast<size_t>(end - begin));
    for (int i = begin; i < end; ++i) usable.push_back(hop.db[static_cast<size_t>(i)]);
    const float noise = medianOf(usable);

    int i = begin;
    while (i < end) {
        if (hop.db[static_cast<size_t>(i)] < noise + snrThresholdDb) {
            ++i;
            continue;
        }
        const int clusterStart = i;
        float peakDb = hop.db[static_cast<size_t>(i)];
        int peakBin = i;
        double weighted = 0.0;
        double weight = 0.0;
        double sumDb = 0.0;
        int count = 0;
        while (i < end && hop.db[static_cast<size_t>(i)] >= noise + snrThresholdDb) {
            const float db = hop.db[static_cast<size_t>(i)];
            if (db > peakDb) {
                peakDb = db;
                peakBin = i;
            }
            const double power = std::pow(10.0, static_cast<double>(db) / 10.0);
            const double hz = hop.centerHz + (static_cast<double>(i) - 0.5 * n) * binHz;
            weighted += hz * power;
            weight += power;
            sumDb += db;
            ++count;
            ++i;
        }
        // Ignore a leftover one-bin spur that is only just over the threshold.
        if (count < 1) continue;
        RfDetection det;
        det.peakHz = hop.centerHz + (static_cast<double>(peakBin) - 0.5 * n) * binHz;
        det.centroidHz = weight > 0.0 ? weighted / weight : det.peakHz;
        det.bandwidthHz = static_cast<double>(count) * binHz;
        det.peakSnrDb = peakDb - noise;
        det.avgSnrDb = static_cast<float>(sumDb / static_cast<double>(count)) - noise;
        det.noiseFloorDb = noise;
        const float meanDb = static_cast<float>(sumDb / static_cast<double>(count));
        det.shape = shapeFor(det.bandwidthHz, peakDb, meanDb, 1.0f);
        out.push_back(std::move(det));
        (void)clusterStart;
    }
    return out;
}

RfExplorerEngine::RfExplorerEngine() = default;

RfExplorerEngine::~RfExplorerEngine() { stop(); }

void RfExplorerEngine::setConfig(const RfExplorerConfig& config) {
    std::lock_guard<std::mutex> lock(mu_);
    config_ = config;
    if (config_.preset != RfRangePreset::Custom) {
        rfRangePresetBounds(config_.preset, config_.startHz, config_.endHz);
    }
    if (config_.endHz < config_.startHz) std::swap(config_.startHz, config_.endHz);
    config_.startHz = std::clamp(config_.startHz, 0.5e6, 1766.0e6);
    config_.endHz = std::clamp(config_.endHz, config_.startHz + 1000.0, 1766.0e6);
    if (!Fft::isPowerOfTwo(config_.fftSize)) config_.fftSize = 4096;
    config_.fftSize = std::clamp(config_.fftSize, 2048, 8192);
    config_.dwellFrames = std::clamp(config_.dwellFrames, 8, 64);
    config_.usableFraction = std::clamp(config_.usableFraction, 0.40, 0.95);
    config_.sampleRate = 2.048e6;
    config_.overviewBins = std::clamp(config_.overviewBins, 2048, 4096);
    config_.snrThresholdDb = std::clamp(config_.snrThresholdDb, 3.0f, 40.0f);
}

RfExplorerConfig RfExplorerEngine::config() const {
    std::lock_guard<std::mutex> lock(mu_);
    return config_;
}

RfExplorerStatus RfExplorerEngine::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    RfExplorerStatus st = status_;
    st.running = running_.load();
    st.paused = paused_.load();
    st.holdsHardware = holdsHardware_.load();
    st.sweepCount = db_.sweepCount();
    if (running_.load()) {
        st.elapsedSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count();
    }
    return st;
}

void RfExplorerEngine::publish(const std::string& message) {
    std::lock_guard<std::mutex> lock(mu_);
    status_.message = message;
}

int64_t RfExplorerEngine::nowUtc() const {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

bool RfExplorerEngine::openDongle() {
    DeviceManager devices;
    if (devices.rtlDeviceCount() <= 0) {
        publish("Connect NESDR SMArt v5 to start an RF Explorer sweep");
        return false;
    }
    rtl_ = std::make_unique<RtlSdrSource>(config().deviceIndex);
    if (!rtl_->open()) {
        publish(rtl_->lastError().empty() ? "Could not open the NESDR" : rtl_->lastError());
        rtl_.reset();
        return false;
    }
    const auto cfg = config();
    rtl_->setSampleRate(cfg.sampleRate);
    rtl_->setPpm(cfg.ppm);
    rtl_->setGainAuto(true);
    rtl_->setRtlAgc(false);
    rtl_->setOffsetTuning(false);
    holdsHardware_ = true;
    return true;
}

void RfExplorerEngine::closeDongle() {
    if (rtl_) rtl_->close();
    rtl_.reset();
    holdsHardware_ = false;
}

bool RfExplorerEngine::recoverDongle() {
    closeDongle();
    for (int attempt = 0; attempt < 8 && !stop_.load(); ++attempt) {
        publish("USB recovery — reopening the NESDR");
        std::this_thread::sleep_for(std::chrono::milliseconds(400 + attempt * 250));
        if (openDongle()) return true;
    }
    return false;
}

bool RfExplorerEngine::tuneHop(double centerHz) {
    if (!rtl_) return false;
    const DirectSampling want = samplingForFrequency(centerHz);
    if (rtl_->directSampling() != want) {
        if (!rtl_->setDirectSampling(want)) return false;
    }
    return rtl_->setCenterFrequency(centerHz);
}

bool RfExplorerEngine::captureHop(double centerHz, RfHopSpectrum& hop) {
    const auto cfg = config();
    if (!tuneHop(centerHz)) return false;
    // Let the tuner and USB pipe settle, then discard the first block.
    std::vector<Complex> discard(static_cast<size_t>(cfg.fftSize));
    if (!rtl_ || rtl_->read(discard.data(), discard.size()) == 0 || rtl_->disconnected()) return false;

    Fft fft(cfg.fftSize);
    std::vector<float> window(static_cast<size_t>(cfg.fftSize));
    hannWindow(window);
    std::vector<Complex> iq(static_cast<size_t>(cfg.fftSize));
    std::vector<double> power(static_cast<size_t>(cfg.fftSize), 0.0);
    std::vector<int> hotFrames(static_cast<size_t>(cfg.fftSize), 0);

    int frames = 0;
    for (int frame = 0; frame < cfg.dwellFrames && !stop_.load(); ++frame) {
        size_t got = 0;
        while (got < iq.size() && !stop_.load()) {
            const size_t n = rtl_ ? rtl_->read(iq.data() + got, iq.size() - got) : 0;
            if (n == 0 || !rtl_ || rtl_->disconnected()) return false;
            got += n;
        }
        if (got < iq.size()) return false;
        applyWindow(iq.data(), window.data(), cfg.fftSize);
        fft.transform(iq, false);
        const float norm = 1.0f / static_cast<float>(cfg.fftSize);
        std::vector<float> frameDb(static_cast<size_t>(cfg.fftSize));
        for (int i = 0; i < cfg.fftSize; ++i) {
            const float mag = std::abs(iq[static_cast<size_t>(i)]) * norm;
            const double p = static_cast<double>(mag) * static_cast<double>(mag);
            power[static_cast<size_t>(i)] += p;
            frameDb[static_cast<size_t>(i)] = 10.0f * std::log10(static_cast<float>(p) + 1.0e-20f);
        }
        Fft::fftShift(frameDb);
        // Frame occupancy is filled after the noise floor is known; stash dB in spec.real temporarily? 
        // Keep a compact per-frame peak later. For shape, count bins well above this frame's median.
        std::vector<float> copy = frameDb;
        const float noise = medianOf(copy);
        for (int i = 0; i < cfg.fftSize; ++i) {
            if (frameDb[static_cast<size_t>(i)] >= noise + cfg.snrThresholdDb) hotFrames[static_cast<size_t>(i)] += 1;
        }
        ++frames;
    }
    if (frames <= 0) return false;

    hop.centerHz = centerHz;
    hop.sampleRate = cfg.sampleRate;
    hop.db.assign(static_cast<size_t>(cfg.fftSize), -140.0f);
    for (int i = 0; i < cfg.fftSize; ++i) {
        const double mean = power[static_cast<size_t>(i)] / static_cast<double>(frames);
        hop.db[static_cast<size_t>(i)] = 10.0f * std::log10(static_cast<float>(mean) + 1.0e-20f);
    }
    Fft::fftShift(hop.db);
    blankDcSpike(hop.db, 3);

    auto detections = clusterHop(hop, cfg.snrThresholdDb, cfg.usableFraction);
    // Refine intermittent tags from per-frame occupancy. hotFrames is still in FFT order,
    // so shift a copy to match the clustered spectrum.
    std::vector<float> occupancy(static_cast<size_t>(cfg.fftSize));
    for (int i = 0; i < cfg.fftSize; ++i) {
        occupancy[static_cast<size_t>(i)] = static_cast<float>(hotFrames[static_cast<size_t>(i)]) / static_cast<float>(frames);
    }
    Fft::fftShift(occupancy);
    const double binHz = cfg.sampleRate / static_cast<double>(cfg.fftSize);
    for (auto& det : detections) {
        const int bin = static_cast<int>(std::lround((det.peakHz - centerHz) / binHz + 0.5 * cfg.fftSize));
        if (bin >= 0 && bin < cfg.fftSize) {
            const float duty = occupancy[static_cast<size_t>(bin)];
            if (duty > 0.05f && duty < 0.70f) det.shape = "Intermittent Pulse";
        }
        db_.observe(det, db_.sweepCount() + 1, nowUtc());
    }

    const int n = cfg.fftSize;
    const int margin = static_cast<int>(std::lround((1.0 - cfg.usableFraction) * 0.5 * n));
    for (int i = margin; i < n - margin; ++i) {
        const double hz = centerHz + (static_cast<double>(i) - 0.5 * n) * binHz;
        db_.accumulateOverview(hz, hop.db[static_cast<size_t>(i)]);
    }
    return true;
}

void RfExplorerEngine::checkpoint(bool force) {
    const auto now = std::chrono::steady_clock::now();
    if (!force && now - lastSave_ < std::chrono::seconds(30)) return;
    db_.saveAtomic();
    lastSave_ = now;
}

bool RfExplorerEngine::start() {
    if (running_.load()) return true;
    stop();
    setConfig(config());
    const auto cfg = config();
    db_.configureOverview(cfg.startHz, cfg.endHz, cfg.overviewBins);
    if (!openDongle()) return false;
    stop_ = false;
    paused_ = false;
    running_ = true;
    started_ = std::chrono::steady_clock::now();
    lastSave_ = started_;
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_.message = "RF Explorer sweep running";
        status_.progress = 0.0f;
        status_.hopIndex = 0;
    }
    worker_ = std::thread([this] { worker(); });
    return true;
}

void RfExplorerEngine::pause() {
    if (!running_.load()) return;
    paused_ = true;
    publish("RF Explorer paused");
}

void RfExplorerEngine::resume() {
    if (!running_.load()) return;
    paused_ = false;
    publish("RF Explorer sweep running");
}

void RfExplorerEngine::stop() {
    stop_ = true;
    paused_ = false;
    if (worker_.joinable()) worker_.join();
    closeDongle();
    running_ = false;
    stop_ = false;
    if (!db_.path().empty()) db_.saveAtomic();
    std::lock_guard<std::mutex> lock(mu_);
    if (status_.message.find("Connect NESDR") == std::string::npos) status_.message = "RF Explorer stopped";
}

void RfExplorerEngine::worker() {
    const auto cfg = config();
    const auto hops = rfHopCenters(cfg.startHz, cfg.endHz, cfg.sampleRate, cfg.usableFraction);
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_.hopCount = static_cast<int>(hops.size());
    }
    int sweep = db_.sweepCount();
    size_t hopIndex = 0;
    bool releasedWhilePaused = false;

    while (!stop_.load()) {
        if (paused_.load()) {
            if (!releasedWhilePaused) {
                closeDongle();
                releasedWhilePaused = true;
                checkpoint(true);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            continue;
        }
        if (releasedWhilePaused) {
            if (!openDongle() && !recoverDongle()) {
                publish("Waiting for the NESDR to return");
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                continue;
            }
            releasedWhilePaused = false;
        }

        if (hopIndex >= hops.size()) {
            sweep += 1;
            db_.finishSweep(sweep, cfg.startHz, cfg.endHz, nowUtc());
            db_.finishOverviewSweep();
            db_.setSweepCount(sweep);
            checkpoint(true);
            hopIndex = 0;
            if (!cfg.continuous) break;
            continue;
        }

        const double center = hops[hopIndex];
        {
            std::lock_guard<std::mutex> lock(mu_);
            status_.currentHz = center;
            status_.hopIndex = static_cast<int>(hopIndex);
            status_.progress = hops.empty() ? 0.0f : static_cast<float>(hopIndex) / static_cast<float>(hops.size());
        }

        RfHopSpectrum hop;
        if (!captureHop(center, hop)) {
            if (stop_.load()) break;
            if (!recoverDongle()) {
                publish("USB error — retrying the current frequency");
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
            continue;
        }
        checkpoint(false);
        ++hopIndex;
    }

    closeDongle();
    running_ = false;
    checkpoint(true);
    publish(cfg.continuous ? "RF Explorer stopped" : "RF Explorer pass complete");
}

}  // namespace nesdr
