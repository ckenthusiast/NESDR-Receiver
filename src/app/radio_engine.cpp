#include "app/radio_engine.hpp"
#include "util/paths.hpp"
#include "util/recording_name.hpp"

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
    demodCfg_.deemphasisUs = 50.0f;
    demod_.configure(sampleRate_.load(), demodCfg_);
    spectrum_.configure(specCfg_, sampleRate_.load(), centerHz_.load());
    bookmarks_.load(bookmarksPath());
    scanner_.configure(ScannerConfig{});
    recordingsPath_ = recordingsDir();
    rds_.reset();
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
        if (cfg.mode == DemodMode::WFM && !demod_.mpx().empty()) {
            rds_.pushMpx(demod_.mpx().data(), demod_.mpx().size(), demod_.ifRate());
            std::lock_guard<std::mutex> lock(rdsMu_);
            rdsPs_ = rds_.ps();
            rdsText_ = rds_.radioText();
            rdsSynced_ = rds_.synced();
        } else {
            rdsSynced_ = false;
        }
        {
            const auto frame = spectrum_.snapshot();
            if (!frame.db.empty()) {
                noiseFloorDb_ = estimateNoiseFloorDb(frame.db, 3);
            }
        }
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

bool RadioEngine::autoConnect() {
    const auto devices = devices_.listRtlDevices();
    if (!devices.empty()) {
        setSourceKind(SourceKind::RtlSdr, devices.front().index);
        if (running() && sourceKind_ == SourceKind::RtlSdr) {
            hardwareConnected_ = true;
            return true;
        }
    }
    hardwareConnected_ = false;
    if (sourceKind_ != SourceKind::Simulated || !running()) {
        setSourceKind(SourceKind::Simulated);
    }
    return false;
}

void RadioEngine::setRegion(Region r) {
    region_ = r;
}

void RadioEngine::applyBand(const BandPlan& band) {
    bandId_ = band.id;
    region_ = band.region == Region::All ? region_ : band.region;
    auto cfg = demod();
    cfg.mode = band.mode;
    cfg.bandwidthHz = band.bandwidthHz;
    cfg.deemphasisUs = band.deemphasisUs;
    setDemod(cfg);
    setDirectSampling(band.direct);
    const double mid = 0.5 * (band.startHz + band.endHz);
    double tune = vfoHz_.load();
    if (tune < band.startHz || tune > band.endHz) tune = snapToBandGrid(band, mid);
    else tune = snapToBandGrid(band, tune);
    setCenter(tune);
    setVfo(tune, true);
    rds_.reset();
}

std::vector<SpectrumPeak> RadioEngine::currentPeaks() const {
    const auto frame = spectrum_.snapshot();
    DetectConfig cfg;
    cfg.snrThresholdDb = seekSnrDb_;
    cfg.dcRejectBins = 3;
    return detectPeaks(frame.db, frame.centerHz, frame.sampleRate, cfg, lockouts_);
}

void RadioEngine::startSeek(int direction) {
    scanActive_ = false;
    seekActive_ = true;
    seekDir_ = direction >= 0 ? 1 : -1;
    seekOriginHz_ = vfoHz_.load();
    settleLeft_ = 0;
    const BandPlan* band = findBandPlan(bandId_);
    if (!band) band = bandForFrequency(vfoHz_.load(), region_);
    if (!band) return;
    setVfo(nextBandChannel(*band, vfoHz_.load(), seekDir_), true);
    settleLeft_ = 4;
}

void RadioEngine::startBandScan() {
    seekActive_ = false;
    scanActive_ = true;
    {
        std::lock_guard<std::mutex> lock(scanMu_);
        scanHits_.clear();
    }
    const BandPlan* band = findBandPlan(bandId_);
    if (!band) band = bandForFrequency(vfoHz_.load(), region_);
    if (!band) {
        scanActive_ = false;
        return;
    }
    scanCursorHz_ = band->startHz;
    setCenter(scanCursorHz_);
    setVfo(scanCursorHz_, false);
    settleLeft_ = 5;
}

void RadioEngine::stopSeekScan() {
    seekActive_ = false;
    scanActive_ = false;
}

void RadioEngine::finishScan() {
    scanActive_ = false;
    std::lock_guard<std::mutex> lock(scanMu_);
    std::sort(scanHits_.begin(), scanHits_.end(),
              [](const ScanHit& a, const ScanHit& b) { return a.frequencyHz < b.frequencyHz; });
}

void RadioEngine::tickSeekScan() {
    if (!seekActive_ && !scanActive_) return;
    if (settleLeft_ > 0) {
        --settleLeft_;
        return;
    }
    const BandPlan* band = findBandPlan(bandId_);
    if (!band) band = bandForFrequency(vfoHz_.load(), region_);
    if (!band) {
        stopSeekScan();
        return;
    }
    const auto peaks = currentPeaks();

    if (seekActive_) {
        const double window = std::max(band->stepHz * 0.6, band->mode == DemodMode::WFM ? 90000.0 : band->stepHz);
        const SpectrumPeak* best = nullptr;
        for (const auto& p : peaks) {
            if (std::fabs(p.frequencyHz - vfoHz_.load()) <= window) {
                if (!best || p.snrDb > best->snrDb) best = &p;
            }
        }
        if (best && best->snrDb >= seekSnrDb_ && !isLockedOut(best->frequencyHz, lockouts_, 8000.0) &&
            std::fabs(vfoHz_.load() - seekOriginHz_) > 1.0) {
            setVfo(snapToBandGrid(*band, best->frequencyHz), true);
            seekActive_ = false;
            return;
        }
        const double next = nextBandChannel(*band, vfoHz_.load(), seekDir_);
        if (std::fabs(next - snapToBandGrid(*band, seekOriginHz_)) < 1.0) {
            seekActive_ = false;
            setVfo(seekOriginHz_, true);
            return;
        }
        setVfo(next, true);
        settleLeft_ = 3;
        return;
    }

    auto hits = collectBandHits(*band, peaks, seekSnrDb_, lockouts_);
    {
        std::lock_guard<std::mutex> lock(scanMu_);
        for (auto& h : hits) {
            bool dup = false;
            for (auto& e : scanHits_) {
                if (std::fabs(e.frequencyHz - h.frequencyHz) < std::max(1000.0, band->stepHz * 0.4)) {
                    if (h.snrDb > e.snrDb) e = h;
                    dup = true;
                    break;
                }
            }
            if (!dup) scanHits_.push_back(h);
        }
    }
    const double hop = sampleRate_.load() * 0.7;
    scanCursorHz_ += hop;
    if (scanCursorHz_ > band->endHz + hop * 0.2) {
        finishScan();
        return;
    }
    setCenter(std::min(scanCursorHz_, band->endHz));
    setVfo(centerHz_.load(), false);
    settleLeft_ = 4;
}

std::vector<ScanHit> RadioEngine::scanResults() const {
    std::lock_guard<std::mutex> lock(scanMu_);
    return scanHits_;
}

void RadioEngine::addLockout(double hz) {
    if (!isLockedOut(hz, lockouts_, 1000.0)) lockouts_.push_back(hz);
}

void RadioEngine::removeLockout(double hz) {
    lockouts_.erase(std::remove_if(lockouts_.begin(), lockouts_.end(),
                                   [&](double f) { return std::fabs(f - hz) < 1500.0; }),
                    lockouts_.end());
}

void RadioEngine::clearLockouts() { lockouts_.clear(); }

std::string RadioEngine::rdsPs() const {
    std::lock_guard<std::mutex> lock(rdsMu_);
    return rdsPs_;
}

std::string RadioEngine::rdsRadioText() const {
    std::lock_guard<std::mutex> lock(rdsMu_);
    return rdsText_;
}

void RadioEngine::setRecordingsPath(std::filesystem::path p) {
    recordingsPath_ = std::move(p);
    ensureDir(recordingsPath_);
}

std::string RadioEngine::stationLabel() const {
    if (demod().mode == DemodMode::WFM) {
        std::string ps = rdsPs();
        while (!ps.empty() && ps.back() == ' ') ps.pop_back();
        if (!ps.empty() && ps.find_first_not_of(' ') != std::string::npos) return ps;
    }
    return {};
}

bool RadioEngine::startAudioRecording() {
    ensureDir(recordingsPath_);
    const auto base = recordingBaseName(vfoHz_.load(), demod().mode, stationLabel());
    return audioRec_.startNamed(recordingsPath_ / (base + ".wav"));
}

bool RadioEngine::startIqRecording(IqFormat format) {
    ensureDir(recordingsPath_);
    const auto base = recordingBaseName(vfoHz_.load(), demod().mode, stationLabel());
    std::string ext = ".cf32";
    if (format == IqFormat::CU8) ext = ".cu8";
    if (format == IqFormat::CS16) ext = ".cs16";
    if (format == IqFormat::WAV) ext = ".wav";
    return iqRec_.startNamed(recordingsPath_ / (base + ext), format, centerHz_.load(), sampleRate_.load());
}

SessionSettings RadioEngine::captureSettings() const {
    SessionSettings s;
    s.frequencyHz = vfoHz_.load();
    const auto cfg = demod();
    s.mode = cfg.mode;
    s.bandwidthHz = cfg.bandwidthHz;
    s.volume = cfg.volume;
    s.squelchDb = cfg.squelchDb;
    s.squelchEnabled = cfg.squelchEnabled;
    s.mute = cfg.mute;
    s.deemphasisUs = cfg.deemphasisUs;
    s.region = region_;
    s.bandId = bandId_;
    s.gainAuto = gainAuto_;
    s.rtlAgc = rtlAgc_;
    s.gainDb = gainDb_;
    s.ppm = ppm_;
    s.sampleRate = sampleRate_.load();
    s.directSampling = direct_;
    s.offsetTuning = offsetTuning_;
    s.lockouts = lockouts_;
    s.recordingsPath = recordingsPath_.string();
    s.seekSnrDb = seekSnrDb_;
    s.fftSize = specCfg_.fftSize;
    return s;
}

void RadioEngine::applySettings(const SessionSettings& s) {
    region_ = s.region;
    bandId_ = s.bandId;
    seekSnrDb_ = s.seekSnrDb;
    lockouts_ = s.lockouts;
    if (!s.recordingsPath.empty()) setRecordingsPath(s.recordingsPath);
    gainAuto_ = s.gainAuto;
    rtlAgc_ = s.rtlAgc;
    gainDb_ = s.gainDb;
    ppm_ = s.ppm;
    direct_ = s.directSampling;
    offsetTuning_ = s.offsetTuning;
    setSampleRate(s.sampleRate);
    auto cfg = demod();
    cfg.mode = s.mode;
    cfg.bandwidthHz = s.bandwidthHz;
    cfg.volume = s.volume;
    cfg.squelchDb = s.squelchDb;
    cfg.squelchEnabled = s.squelchEnabled;
    cfg.mute = s.mute;
    cfg.deemphasisUs = s.deemphasisUs;
    setDemod(cfg);
    setVfo(s.frequencyHz, true);
    applyHardware();
    auto sc = spectrumConfig();
    sc.fftSize = s.fftSize;
    setSpectrumConfig(sc);
}

}  // namespace nesdr
