#include "app/radio_engine.hpp"
#include "util/paths.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace nesdr {

RadioEngine::RadioEngine() {
    sim_ = std::make_unique<SimulatedSource>();
    rtl_ = std::make_unique<RtlSdrSource>(0);
    iq_ = std::make_unique<IqFileSource>();
    demodCfg_.mode = DemodMode::WFM;
    demodCfg_.bandwidthHz = defaultBandwidth(DemodMode::WFM);
    demod_.configure(sampleRate_.load(), demodCfg_);
    spectrum_.configure(specCfg_, sampleRate_.load(), centerHz_.load());
    bookmarks_.load(bookmarksPath());
    scanner_.configure(ScannerConfig{});
}

RadioEngine::~RadioEngine() {
    stop();
    bookmarks_.save(bookmarksPath());
}

ISdrSource* RadioEngine::source() {
    switch (sourceKind_) {
        case SourceKind::RtlSdr: return rtl_.get();
        case SourceKind::IqFile: return iq_.get();
        case SourceKind::Simulated:
        default: return sim_.get();
    }
}

IqFileSource* RadioEngine::iqSource() {
    return iq_.get();
}

bool RadioEngine::start() {
    stop();
    ISdrSource* src = source();
    if (sourceKind_ == SourceKind::RtlSdr) {
        rtl_ = std::make_unique<RtlSdrSource>(rtlIndex_);
        src = rtl_.get();
    }
    src->setSampleRate(sampleRate_.load());
    src->setCenterFrequency(centerHz_.load());
    src->setRealtime(true);
    if (!src->open()) {
        lastError_ = "Failed to open source";
        if (sourceKind_ == SourceKind::RtlSdr) {
            lastError_ = rtl_->lastError();
        }
        return false;
    }
    applyHardware();
    demod_.configure(src->sampleRate(), demodCfg_);
    demod_.setVfoOffset(vfoHz_.load() - src->centerFrequency());
    spectrum_.configure(specCfg_, src->sampleRate(), src->centerFrequency());
    audioBuf_.clear();
    running_ = true;
    worker_ = std::thread([this] { worker(); });
    lastError_.clear();
    return true;
}

void RadioEngine::stop() {
    running_ = false;
    if (worker_.joinable()) {
        worker_.join();
    }
    if (sim_) sim_->close();
    if (rtl_) rtl_->close();
    if (iq_) iq_->close();
    audioRec_.stop();
    iqRec_.stop();
}

void RadioEngine::setSourceKind(SourceKind kind, int rtlIndex) {
    const bool was = running_.load();
    if (was) stop();
    sourceKind_ = kind;
    rtlIndex_ = rtlIndex;
    if (was) start();
}

bool RadioEngine::loadIqFile(const std::filesystem::path& path) {
    const bool was = running_.load();
    if (was) stop();
    sourceKind_ = SourceKind::IqFile;
    const bool ok = iq_->load(path, guessIqFormat(path));
    if (ok) {
        centerHz_ = iq_->centerFrequency();
        sampleRate_ = iq_->sampleRate();
        vfoHz_ = centerHz_.load();
    } else {
        lastError_ = "Failed to load IQ file";
    }
    if (was || ok) start();
    return ok;
}

void RadioEngine::setVfo(double hz, bool retuneCenter) {
    vfoHz_ = hz;
    if (vfoB_) vfoBFreq_ = hz;
    else vfoA_ = hz;
    if (retuneCenter) {
        maybeRetuneCenter();
    }
}

void RadioEngine::setCenter(double hz) {
    centerHz_ = hz;
    if (auto* s = source(); s && s->isOpen()) {
        s->setCenterFrequency(hz);
        spectrum_.setCenter(hz);
    }
}

void RadioEngine::maybeRetuneCenter() {
    const double fs = sampleRate_.load();
    const double vfo = vfoHz_.load();
    double center = centerHz_.load();
    if (sourceKind_ == SourceKind::IqFile) {
        return;
    }
    if (std::abs(vfo - center) > fs * 0.40) {
        center = vfo;
        setCenter(center);
    }
}

void RadioEngine::setSampleRate(double sps) {
    sampleRate_ = sps;
    if (auto* s = source(); s && s->isOpen()) {
        s->setSampleRate(sps);
        demod_.configure(sps, demodCfg_);
        spectrum_.setSampleRate(sps);
    }
}

void RadioEngine::setDemod(const DemodConfig& cfg) {
    std::lock_guard<std::mutex> lock(mu_);
    demodCfg_ = cfg;
    demod_.setConfig(cfg);
}

DemodConfig RadioEngine::demod() const {
    std::lock_guard<std::mutex> lock(mu_);
    return demodCfg_;
}

void RadioEngine::applyHardware() {
    auto* s = source();
    if (!s) return;
    s->setGainAuto(gainAuto_);
    s->setRtlAgc(rtlAgc_);
    s->setGainDb(gainDb_);
    s->setPpm(ppm_);
    s->setDirectSampling(direct_);
    s->setOffsetTuning(offsetTuning_);
}

void RadioEngine::setGainAuto(bool on) { gainAuto_ = on; applyHardware(); }
void RadioEngine::setRtlAgc(bool on) { rtlAgc_ = on; applyHardware(); }
void RadioEngine::setGainDb(float db) { gainDb_ = db; applyHardware(); }
void RadioEngine::setPpm(int ppm) { ppm_ = ppm; applyHardware(); }
void RadioEngine::setDirectSampling(DirectSampling mode) {
    direct_ = mode;
    applyHardware();
    if (sourceKind_ == SourceKind::Simulated) {
        sim_->setDirectSampling(mode);
    }
}
void RadioEngine::setOffsetTuning(bool on) { offsetTuning_ = on; applyHardware(); }

std::vector<float> RadioEngine::gainSteps() const {
    if (rtl_) {
        return rtl_->gainSteps();
    }
    std::vector<float> steps;
    for (int g : {0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254, 280, 297, 328,
                  338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496}) {
        steps.push_back(g / 10.0f);
    }
    return steps;
}

void RadioEngine::setSpectrumConfig(const SpectrumConfig& cfg) {
    specCfg_ = cfg;
    spectrum_.configure(specCfg_, sampleRate_.load(), centerHz_.load());
}

SpectrumConfig RadioEngine::spectrumConfig() const { return specCfg_; }

SpectrumFrame RadioEngine::spectrum() const { return spectrum_.snapshot(); }

RadioStatus RadioEngine::status() const {
    RadioStatus st;
    st.running = running_.load();
    st.source = sourceKind_;
    st.centerHz = centerHz_.load();
    st.vfoHz = vfoHz_.load();
    st.sampleRate = sampleRate_.load();
    st.signalDb = signalDb_.load();
    st.squelchOpen = squelchOpen_.load();
    st.mode = demodCfg_.mode;
    st.message = lastError_;
    switch (sourceKind_) {
        case SourceKind::Simulated: st.sourceName = "Simulated SDR"; break;
        case SourceKind::RtlSdr: st.sourceName = rtl_ ? rtl_->name() : "RTL-SDR"; break;
        case SourceKind::IqFile: st.sourceName = iq_ ? iq_->name() : "IQ File"; break;
    }
    return st;
}

size_t RadioEngine::pullAudio(float* out, size_t n) {
    if (audioPlayer_.playing()) {
        return audioPlayer_.pull(out, n);
    }
    const size_t got = audioBuf_.read(out, n);
    if (got < n) {
        std::fill(out + got, out + n, 0.0f);
    }
    return got;
}

PeakResult RadioEngine::snapToPeak(bool wholeView, double searchHz) {
    const auto frame = spectrum_.snapshot();
    auto peak = Autotune::findPeak(frame, vfoHz_.load(), searchHz, wholeView);
    if (peak.found) {
        setVfo(peak.frequencyHz, true);
    }
    return peak;
}

void RadioEngine::startScanner() {
    scanner_.start();
    setVfo(scanner_.currentFrequency(), true);
}

void RadioEngine::stopScanner() {
    scanner_.stop();
}

void RadioEngine::tickScanner() {
    if (!scanner_.running()) {
        return;
    }
    const auto frame = spectrum_.snapshot();
    float noise = -90.0f;
    if (!frame.db.empty()) {
        std::vector<float> tmp = frame.db;
        std::nth_element(tmp.begin(), tmp.begin() + tmp.size() / 2, tmp.end());
        noise = tmp[tmp.size() / 2];
    }
    const auto peak = Autotune::findPeak(frame, scanner_.currentFrequency(), scanner_.config().stepHz, false, 4000.0);
    const float power = peak.found ? peak.powerDb : signalDb_.load();
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const double hz = scanner_.tick(now, power, noise);
    if (std::abs(hz - vfoHz_.load()) > 1.0) {
        setVfo(hz, true);
        auto cfg = demod();
        cfg.mode = scanner_.config().mode;
        cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        setDemod(cfg);
    }
}

void RadioEngine::selectVfoA() {
    if (vfoB_) {
        vfoBFreq_ = vfoHz_.load();
        vfoB_ = false;
        setVfo(vfoA_, true);
    }
}

void RadioEngine::selectVfoB() {
    if (!vfoB_) {
        vfoA_ = vfoHz_.load();
        vfoB_ = true;
        setVfo(vfoBFreq_, true);
    }
}

void RadioEngine::swapVfos() {
    std::swap(vfoA_, vfoBFreq_);
    setVfo(vfoB_ ? vfoBFreq_ : vfoA_, true);
}

std::string RadioEngine::lastError() const { return lastError_; }

void RadioEngine::worker() {
    constexpr size_t kBlock = 16384;
    std::vector<Complex> iq(kBlock);
    std::vector<float> audio(kBlock);
    auto lastAfc = std::chrono::steady_clock::now();

    while (running_.load()) {
        ISdrSource* src = source();
        if (!src || !src->isOpen()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        const size_t n = src->read(iq.data(), kBlock);
        if (n == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }

        centerHz_ = src->centerFrequency();
        sampleRate_ = src->sampleRate();
        spectrum_.setCenter(centerHz_.load());
        spectrum_.push(iq.data(), n);

        if (iqRec_.recording()) {
            iqRec_.push(iq.data(), n);
        }

        DemodConfig cfg;
        {
            std::lock_guard<std::mutex> lock(mu_);
            cfg = demodCfg_;
            demod_.setVfoOffset(vfoHz_.load() - centerHz_.load());
        }
        const size_t na = demod_.process(iq.data(), n, audio.data(), audio.size());
        signalDb_ = demod_.signalDb();
        squelchOpen_ = demod_.squelchOpen();
        if (na > 0) {
            audioBuf_.write(audio.data(), na);
            if (audioRec_.recording()) {
                audioRec_.push(audio.data(), na, squelchOpen_.load());
            }
        }

        if (afc_.load()) {
            const auto now = std::chrono::steady_clock::now();
            if (now - lastAfc > std::chrono::milliseconds(80)) {
                lastAfc = now;
                const double adj = Autotune::afcAdjust(spectrum_.snapshot(), vfoHz_.load(), 8000.0);
                if (std::abs(adj) > 5.0) {
                    setVfo(vfoHz_.load() + adj, false);
                }
            }
        }
    }
}

}  // namespace nesdr
