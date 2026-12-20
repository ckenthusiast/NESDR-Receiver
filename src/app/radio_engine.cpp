#include "app/radio_engine.hpp"
#include "scanner/signal_class.hpp"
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
    demodCfg_.squelchEnabled = false;
    demod_.configure(sampleRate_.load(), demodCfg_);
    spectrum_.configure(specCfg_, sampleRate_.load(), centerHz_.load());
    bookmarks_.load(bookmarksPath());
    scanner_.configure(ScannerConfig{});
    recordingsPath_ = recordingsDir();
    rds_.reset();
    cleanCfg_.autoClean = true;
    cleanCfg_.noiseBlanker = true;
    cleanCfg_.adaptiveIf = true;
    cleanCfg_.mpxLowpass = true;
    cleanCfg_.adaptiveHiCut = true;
    cleanCfg_.softSquelch = true;
    cleanCfg_.autoAfc = true;
    cleanCfg_.clipGuard = true;
    cleanCfg_.nr = NrMode::Auto;
    demod_.setClean(cleanCfg_);
    afc_ = false;
    freqDb_.load();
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
        hardwareConnected_ = false;
        return false;
    }
    applyHardware();
    demod_.configure(src->sampleRate(), demodCfg_);
    demod_.setVfoOffset(vfoHz_.load() - src->centerFrequency());
    spectrum_.configure(specCfg_, src->sampleRate(), src->centerFrequency());
    audioBuf_.clear();
    running_ = true;
    worker_ = std::thread([this] { worker(); });
    hardwareConnected_ = (sourceKind_ == SourceKind::RtlSdr);
    rtlLost_ = false;
    lastError_.clear();
    return true;
}

bool RadioEngine::beginDabCapture(double centerHz) {
    if (tvCapture_.load()) endTvCapture();
    if (!running_.load() && !start()) return false;
    stopAutomation();
    stopScanner();
    stopSeekScan();
    if (!dabSaved_) {
        dabPrevRate_ = sampleRate_.load();
        dabPrevCenter_ = centerHz_.load();
        dabPrevVfo_ = vfoHz_.load();
        dabPrevDemod_ = demod();
        dabPrevDirect_ = direct_;
        dabSaved_ = true;
    }
    if (direct_ != DirectSampling::Disabled) setDirectSampling(DirectSampling::Disabled);
    setSampleRate(2048000.0);
    setCenter(centerHz);
    vfoHz_ = centerHz;
    {
        std::lock_guard<std::mutex> lock(dabMu_);
        dabRing_.clear();
    }
    dabCapture_ = true;
    return true;
}

void RadioEngine::endDabCapture() {
    dabCapture_ = false;
    {
        std::lock_guard<std::mutex> lock(dabMu_);
        dabRing_.clear();
    }
    if (!dabSaved_) return;
    setDirectSampling(dabPrevDirect_);
    setSampleRate(dabPrevRate_);
    setCenter(dabPrevCenter_);
    setVfo(dabPrevVfo_, false);
    setDemod(dabPrevDemod_);
    dabSaved_ = false;
}

void RadioEngine::setDabCenter(double hz) {
    if (!dabCapture_.load()) return;
    setCenter(hz);
    vfoHz_ = hz;
}

size_t RadioEngine::readDabIq(Complex* out, size_t n) {
    std::lock_guard<std::mutex> lock(dabMu_);
    return dabRing_.read(out, n);
}

size_t RadioEngine::dabIqAvailable() const {
    std::lock_guard<std::mutex> lock(dabMu_);
    return dabRing_.size();
}

bool RadioEngine::beginTvCapture(double centerHz, double sampleRate) {
    if (dabCapture_.load()) return false;
    if (!running_.load() && !start()) return false;
    stopAutomation();
    stopScanner();
    stopSeekScan();
    if (!dabSaved_) {
        dabPrevRate_ = sampleRate_.load();
        dabPrevCenter_ = centerHz_.load();
        dabPrevVfo_ = vfoHz_.load();
        dabPrevDemod_ = demod();
        dabPrevDirect_ = direct_;
        dabSaved_ = true;
    }
    if (direct_ != DirectSampling::Disabled) setDirectSampling(DirectSampling::Disabled);
    setSampleRate(sampleRate);
    setCenter(centerHz);
    vfoHz_ = centerHz;
    {
        std::lock_guard<std::mutex> lock(dabMu_);
        dabRing_.clear();
    }
    tvCapture_ = true;
    return true;
}

void RadioEngine::endTvCapture() {
    tvCapture_ = false;
    {
        std::lock_guard<std::mutex> lock(dabMu_);
        dabRing_.clear();
    }
    if (!dabSaved_ || dabCapture_.load()) return;
    setDirectSampling(dabPrevDirect_);
    setSampleRate(dabPrevRate_);
    setCenter(dabPrevCenter_);
    setVfo(dabPrevVfo_, false);
    setDemod(dabPrevDemod_);
    dabSaved_ = false;
}

void RadioEngine::setTvCenter(double hz) {
    if (!tvCapture_.load()) return;
    setCenter(hz);
    vfoHz_ = hz;
}

size_t RadioEngine::readTvIq(Complex* out, size_t n) {
    std::lock_guard<std::mutex> lock(dabMu_);
    return dabRing_.read(out, n);
}

void RadioEngine::releaseHardware() {
    stop();
    hardwareConnected_ = false;
}

void RadioEngine::stop() {
    const bool stoppingRtl = sourceKind_ == SourceKind::RtlSdr;
    dabCapture_ = false;
    tvCapture_ = false;
    running_ = false;
    if (worker_.joinable()) {
        worker_.join();
    }
    if (sim_) sim_->close();
    if (rtl_) rtl_->close();
    if (iq_) iq_->close();
    audioRec_.stop();
    iqRec_.stop();
    if (stoppingRtl) {
        hardwareConnected_ = false;
    }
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
    if (demodCfg_.mode == DemodMode::CW) demodCfg_.agc = false;
    demod_.setConfig(demodCfg_);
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
        if (sourceKind_ == SourceKind::RtlSdr && rtl_ && rtl_->disconnected()) {
            rtlLost_ = true;
        }
        if (n == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            continue;
        }

        if (dabCapture_.load() || tvCapture_.load()) {
            std::lock_guard<std::mutex> lock(dabMu_);
            if (dabCapture_.load() || tvCapture_.load()) dabRing_.write(iq.data(), n);
            centerHz_ = src->centerFrequency();
            sampleRate_ = src->sampleRate();
            continue;
        }

        centerHz_ = src->centerFrequency();
        sampleRate_ = src->sampleRate();
        spectrum_.setCenter(centerHz_.load());
        spectrum_.push(iq.data(), n);
        {
            size_t clipped = 0;
            for (size_t i = 0; i < n; ++i) {
                if (std::fabs(iq[i].real()) > 0.98f || std::fabs(iq[i].imag()) > 0.98f) ++clipped;
            }
            clipFraction_ = n ? static_cast<float>(clipped) / static_cast<float>(n) : 0.0f;
        }
        hub_.pushIq(iq.data(), n, sampleRate_.load());

        if (iqRec_.recording()) {
            iqRec_.push(iq.data(), n);
        }

        DemodConfig cfg;
        {
            std::lock_guard<std::mutex> lock(mu_);
            cfg = demodCfg_;
            demod_.setVfoOffset(vfoHz_.load() - centerHz_.load());
        }
        const float snrNow = demod_.signalDb() - noiseFloorDb_.load();
        demod_.setMeasuredSnr(snrNow);
        const size_t na = demod_.process(iq.data(), n, audio.data(), audio.size());
        signalDb_ = demod_.signalDb();
        squelchOpen_ = demod_.squelchOpen();
        hub_.setFrequency(vfoHz_.load(), cfg.mode);
        hub_.setLevels(snrNow, signalDb_.load());
        if (cfg.mode == DemodMode::WFM && !demod_.mpx().empty()) {
            rds_.pushMpx(demod_.mpx().data(), demod_.mpx().size(), demod_.ifRate());
            hub_.pushMpx(demod_.mpx().data(), demod_.mpx().size(), demod_.ifRate());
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
            const auto& decodeAudio = demod_.decoderAudio();
            if (decodeAudio.size() >= na) {
                hub_.pushAudio(decodeAudio.data(), na, Demodulator::kAudioRate);
            } else {
                hub_.pushAudio(audio.data(), na, Demodulator::kAudioRate);
            }
            audioBuf_.write(audio.data(), na);
            if (audioRec_.recording()) {
                audioRec_.push(audio.data(), na, squelchOpen_.load());
            }
        }

        const bool analogMode =
            cfg.mode == DemodMode::WFM || cfg.mode == DemodMode::NFM || cfg.mode == DemodMode::AM;
        const bool autoAfc = cleanCfg_.autoClean && cleanCfg_.autoAfc && analogMode;
        // Digital channels must stay on the dial frequency. AFC walking onto a
        // sideband or keying spur breaks CW, RTTY and APRS.
        if ((afc_.load() || autoAfc) && analogMode && !hub_.holdingDigital()) {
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
        if (running() && sourceKind_ == SourceKind::RtlSdr && hardwareConnected_) {
            preferSimulated_ = false;
            return true;
        }
    }
    hardwareConnected_ = false;
    if (sourceKind_ != SourceKind::Simulated || !running()) {
        setSourceKind(SourceKind::Simulated);
        if (!running()) start();
    }
    return false;
}

void RadioEngine::noteManualSource(SourceKind kind) {
    if (kind == SourceKind::Simulated) {
        // Stay on Simulated only when the user chose it while a dongle was live.
        preferSimulated_ = hardwareConnected_ || sourceKind_ == SourceKind::RtlSdr;
    } else if (kind == SourceKind::RtlSdr) {
        preferSimulated_ = false;
    }
}

RadioEngine::HotplugAction RadioEngine::fallbackFromRtl(const std::string& message) {
    rtlLost_ = false;
    preferSimulated_ = false;
    stop();
    sourceKind_ = SourceKind::Simulated;
    hardwareConnected_ = false;
    if (!start()) {
        lastError_ = message;
        return HotplugAction::Disconnected;
    }
    lastError_ = message;
    return HotplugAction::Disconnected;
}

RadioEngine::HotplugAction RadioEngine::pollHotplug() {
    if (hotplugPaused_) {
        return HotplugAction::None;
    }
    if (sourceKind_ != SourceKind::RtlSdr) {
        rtlLost_ = false;
    } else if (rtlLost_.load()) {
        return fallbackFromRtl("NESDR disconnected — fell back to Simulated SDR");
    }
    if (sourceKind_ == SourceKind::IqFile) {
        return HotplugAction::None;
    }

    const auto now = std::chrono::steady_clock::now();
    if (lastHotplug_.time_since_epoch().count() != 0 &&
        now - lastHotplug_ < std::chrono::seconds(2)) {
        return HotplugAction::None;
    }
    lastHotplug_ = now;

    if (preferSimulated_ || sourceKind_ != SourceKind::Simulated) {
        return HotplugAction::None;
    }
    // Device count is a cheap libusb query; full USB strings are read only
    // when a dongle is actually present and we are about to open it.
    if (devices_.rtlDeviceCount() <= 0) {
        return HotplugAction::None;
    }
    const auto devices = devices_.listRtlDevices();
    if (devices.empty()) {
        return HotplugAction::None;
    }
    setSourceKind(SourceKind::RtlSdr, devices.front().index);
    if (!running()) start();
    if (running() && sourceKind_ == SourceKind::RtlSdr && hardwareConnected_) {
        lastError_.clear();
        return HotplugAction::Connected;
    }
    hardwareConnected_ = false;
    sourceKind_ = SourceKind::Simulated;
    if (!running()) start();
    return HotplugAction::None;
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
    // Broadcast FM is listened to continuously. The -55 dB NFM squelch
    // silences ordinary indoor stations, so leave it off on WFM.
    // Airband, marine, PMR, FRS and the other voice bands keep squelch.
    cfg.squelchEnabled = band.mode != DemodMode::WFM;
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

double RadioEngine::nowSec() const {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void RadioEngine::setClean(const CleanConfig& cfg) {
    cleanCfg_ = cfg;
    std::lock_guard<std::mutex> lock(mu_);
    demod_.setClean(cfg);
}

CleanStatus RadioEngine::cleanStatus() const {
    std::lock_guard<std::mutex> lock(mu_);
    return demod_.cleanStatus();
}

void RadioEngine::setDecoderToggles(const DecoderToggles& t) { hub_.setToggles(t); }

std::string RadioEngine::automationWavelength() const { return wavelengthLabel(vfoHz_.load()); }

std::vector<ScanSignal> RadioEngine::currentScanSignals() const {
    std::lock_guard<std::mutex> lock(histMu_);
    auto rows = session_.signals;
    for (auto& s : rows) freqDb_.enrich(s, region_);
    return rows;
}

void RadioEngine::seedDemoScanHistory() {
    std::lock_guard<std::mutex> lock(histMu_);
    if (!session_.signals.empty()) return;
    session_ = history_.beginSession("Demo", regionName(region_));
    const double freqs[] = {144.800e6, 145.500e6, 121.500e6, 100.200e6, 156.800e6};
    const DemodMode modes[] = {DemodMode::NFM, DemodMode::NFM, DemodMode::AM, DemodMode::WFM, DemodMode::NFM};
    const char* bands[] = {"2m Amateur", "2m Amateur", "Airband", "FM Broadcast", "Marine VHF"};
    for (int i = 0; i < 5; ++i) {
        ScanSignal s;
        s.frequencyHz = freqs[i];
        s.mode = modes[i];
        s.bandName = bands[i];
        s.peakDbfs = -28.0f - static_cast<float>(i) * 3.0f;
        s.snrDb = 22.0f - static_cast<float>(i);
        s.sUnit = sUnitLabel(s.peakDbfs);
        s.wavelength = wavelengthLabel(s.frequencyHz);
        s.bandwidthHz = defaultBandwidth(s.mode);
        s.category = contentCategory(s.frequencyHz, s.mode, s.bandName, "");
        freqDb_.enrich(s, region_);
        history_.record(session_, s);
    }
}

void RadioEngine::tuneSignal(const ScanSignal& s) {
    auto cfg = demod();
    cfg.mode = s.mode;
    if (s.bandwidthHz > 0.0f) cfg.bandwidthHz = s.bandwidthHz;
    setDemod(cfg);
    setDirectSampling(samplingForFrequency(s.frequencyHz));
    setVfo(s.frequencyHz, true);
}

void RadioEngine::applySweepBand(const SweepBand& band, double cursorHz) {
    autoBand_ = band.name;
    setSampleRate(band.sampleRate);
    setDirectSampling(samplingForFrequency(cursorHz));
    auto cfg = demod();
    cfg.mode = band.mode;
    cfg.bandwidthHz = band.bandwidthHz;
    cfg.deemphasisUs = band.deemphasisUs;
    setDemod(cfg);
    setCenter(cursorHz);
    setVfo(cursorHz, false);
}

void RadioEngine::beginAutomation(const std::string& kind) {
    stopSeekScan();
    stopScanner();
    autoActive_ = true;
    autoPaused_ = false;
    autoKind_ = kind;
    autoHits_ = 0;
    autoIndex_ = 0;
    autoPhase_ = 0;
    dwellQueue_.clear();
    dwellIndex_ = 0;
    autoProgress_ = 0.0f;
    {
        std::lock_guard<std::mutex> lock(histMu_);
        session_ = history_.beginSession(kind, regionName(region_));
    }
    autoWaitUntil_ = nowSec() + 0.05;
}

void RadioEngine::startAllBandScan() {
    demoChain_ = false;
    autoBands_ = sweepBandsFor(region_);
    hunt_.clear();
    beginAutomation("All bands");
    if (!autoBands_.empty()) {
        autoCursorHz_ = autoBands_.front().startHz;
        applySweepBand(autoBands_.front(), autoCursorHz_);
    }
}

void RadioEngine::startFullSpectrumScan() {
    demoChain_ = false;
    autoBands_ = {fullSpectrumBand(region_)};
    hunt_.clear();
    beginAutomation("Full spectrum");
    autoCursorHz_ = autoBands_.front().startHz;
    applySweepBand(autoBands_.front(), autoCursorHz_);
}

void RadioEngine::startDigitalHunt() {
    demoChain_ = false;
    hunt_ = digitalHuntTargets(region_);
    autoBands_.clear();
    beginAutomation("Digital hunt");
    autoPhase_ = 1;
    if (!hunt_.empty()) {
        SweepBand b;
        b.name = hunt_.front().name;
        b.mode = hunt_.front().mode;
        b.bandwidthHz = hunt_.front().bandwidthHz;
        b.sampleRate = hunt_.front().sampleRate;
        b.deemphasisUs = defaultDeemphasisUs(region_);
        applySweepBand(b, hunt_.front().frequencyHz);
        autoWaitUntil_ = nowSec() + hunt_.front().dwellSec;
    }
}

void RadioEngine::startDemoAutomation() {
    startAllBandScan();
    demoChain_ = true;
}

void RadioEngine::pauseAutomation() { autoPaused_ = true; }

void RadioEngine::resumeAutomation() {
    autoPaused_ = false;
    autoWaitUntil_ = nowSec() + 0.05;
}

void RadioEngine::stopAutomation() {
    if (autoActive_) finishAutomation();
    autoActive_ = false;
    autoPaused_ = false;
    demoChain_ = false;
}

void RadioEngine::finishAutomation() {
    std::lock_guard<std::mutex> lock(histMu_);
    if (!session_.id.empty()) history_.finishSession(session_);
}

static float occupiedBandwidthHz(const SpectrumFrame& frame, double hz) {
    if (frame.db.size() < 8 || frame.sampleRate <= 0.0) return 0.0f;
    const int n = static_cast<int>(frame.db.size());
    const double binHz = frame.sampleRate / static_cast<double>(n);
    int bin = static_cast<int>(std::lround((hz - (frame.centerHz - frame.sampleRate * 0.5)) / binHz));
    bin = std::clamp(bin, 1, n - 2);
    const float peak = frame.db[static_cast<size_t>(bin)];
    const float edge = peak - 18.0f;
    int lo = bin;
    int hi = bin;
    while (lo > 1 && frame.db[static_cast<size_t>(lo)] > edge) --lo;
    while (hi < n - 2 && frame.db[static_cast<size_t>(hi)] > edge) ++hi;
    return static_cast<float>(std::max(1, hi - lo) * binHz);
}

static double dwellSeconds(const ScanSignal& hit) {
    if (hit.mode == DemodMode::CW || std::fabs(hit.frequencyHz - 7.030e6) < 4000.0 ||
        std::fabs(hit.frequencyHz - 14.060e6) < 4000.0) {
        return 5.5;
    }
    if (hit.mode == DemodMode::WFM || (hit.frequencyHz >= 87.5e6 && hit.frequencyHz <= 108.0e6)) return 3.2;
    if (std::fabs(hit.frequencyHz - 14.085e6) < 4000.0) return 3.4;
    if (std::fabs(hit.frequencyHz - 144.800e6) < 8000.0 || std::fabs(hit.frequencyHz - 144.390e6) < 8000.0) return 2.6;
    if (std::fabs(hit.frequencyHz - 153.350e6) < 12000.0 || std::fabs(hit.frequencyHz - 466.075e6) < 12000.0 ||
        std::fabs(hit.frequencyHz - 929.612e6) < 15000.0) {
        return 2.8;
    }
    if (std::fabs(hit.frequencyHz - 1090.0e6) < 1.5e6) return 3.0;
    return 0.32;
}

void RadioEngine::recordDwell(const ScanSignal& seed) {
    ScanSignal s = seed;
    s.peakDbfs = std::max(s.peakDbfs, signalDb_.load());
    s.snrDb = std::max(s.snrDb, signalDb_.load() - noiseFloorDb_.load());
    s.sUnit = sUnitLabel(s.peakDbfs);
    s.wavelength = wavelengthLabel(s.frequencyHz);
    s.channelName = matchChannelName(s.frequencyHz, region_);
    std::string decoded;
    std::vector<std::string> seenProto;
    const auto msgs = hub_.messages();
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it) {
        if (std::fabs(it->frequencyHz - s.frequencyHz) >= 20000.0 &&
            std::fabs(it->frequencyHz - vfoHz_.load()) >= 20000.0) {
            continue;
        }
        if (std::find(seenProto.begin(), seenProto.end(), it->protocol) != seenProto.end()) continue;
        seenProto.push_back(it->protocol);
        if (!decoded.empty()) decoded += " | ";
        decoded += it->protocol + " " + it->text;
    }
    s.decoded = decoded;
    s.category = contentCategory(s.frequencyHz, s.mode, s.bandName, s.decoded);
    freqDb_.enrich(s, region_);
    s.mode = demod().mode;
    const float occupied = occupiedBandwidthHz(spectrum(), s.frequencyHz);
    const float demodBw = demod().bandwidthHz;
    if (occupied > 200.0f && occupied < std::max(20000.0f, demodBw * 3.0f)) s.bandwidthHz = occupied;
    else s.bandwidthHz = demodBw;
    std::lock_guard<std::mutex> lock(histMu_);
    history_.record(session_, s);
    autoHits_ = static_cast<int>(session_.signals.size());
}

void RadioEngine::tickAutomation() {
    // Adaptive cleanup and clip guard run even while listening.
    const double now = nowSec();
    if (cleanCfg_.autoClean && now - lastCleanAdjust_ > 0.25) {
        lastCleanAdjust_ = now;
        if (cleanCfg_.adaptiveIf) {
            const float snr = signalDb_.load() - noiseFloorDb_.load();
            bool splash = false;
            const auto peaks = currentPeaks();
            int near = 0;
            for (const auto& p : peaks) {
                if (std::fabs(p.frequencyHz - vfoHz_.load()) < std::max(20000.0, demod().bandwidthHz * 1.6)) ++near;
            }
            splash = near > 1;
            float want = cleanCfg_.manualIfHz > 0.0f
                             ? cleanCfg_.manualIfHz
                             : adaptiveIfBandwidth(demod().mode, snr, splash, demod().bandwidthHz);
            // RDS sits at 57 kHz, so a 110 kHz WFM filter would cut the subcarrier.
            if (cleanCfg_.manualIfHz <= 0.0f && demod().mode == DemodMode::WFM && hub_.toggles().rds &&
                hub_.toggles().autoDetect) {
                want = std::max(want, 160000.0f);
            }
            if (std::fabs(want - demod().bandwidthHz) > 400.0f) {
                auto cfg = demod();
                cfg.bandwidthHz = want;
                setDemod(cfg);
            }
        }
        if (cleanCfg_.clipGuard && sourceKind_ == SourceKind::RtlSdr && !gainAuto_) {
            const float next = clipGuardGainDb(gainDb_, clipFraction_.load(), signalDb_.load(), 0.0f, 49.6f);
            if (std::fabs(next - gainDb_) > 0.2f) setGainDb(next);
        }
    }

    if (!autoActive_ || autoPaused_) return;
    if (now < autoWaitUntil_) return;

    if (!hunt_.empty()) {
        if (autoIndex_ < hunt_.size()) {
            const auto& t = hunt_[autoIndex_];
            ScanSignal s;
            s.frequencyHz = t.frequencyHz;
            s.bandName = t.name;
            s.mode = t.mode;
            s.peakDbfs = signalDb_.load();
            s.snrDb = signalDb_.load() - noiseFloorDb_.load();
            recordDwell(s);
            ++autoIndex_;
            autoProgress_ = static_cast<float>(autoIndex_) / static_cast<float>(hunt_.size());
            if (autoIndex_ >= hunt_.size()) {
                finishAutomation();
                if (continuousWatch_) {
                    startDigitalHunt();
                } else {
                    autoActive_ = false;
                }
                return;
            }
            const auto& n = hunt_[autoIndex_];
            SweepBand b;
            b.name = n.name;
            b.mode = n.mode;
            b.bandwidthHz = n.bandwidthHz;
            b.sampleRate = n.sampleRate;
            b.deemphasisUs = defaultDeemphasisUs(region_);
            applySweepBand(b, n.frequencyHz);
            autoWaitUntil_ = nowSec() + n.dwellSec;
        }
        return;
    }

    if (autoBands_.empty()) {
        autoActive_ = false;
        return;
    }
    SweepBand band = autoBands_[std::min(autoIndex_, autoBands_.size() - 1)];
    if (band.id == "full") {
        band.direct = samplingForFrequency(autoCursorHz_);
        if (autoCursorHz_ < 24.0e6) {
            band.mode = DemodMode::AM;
            band.bandwidthHz = 6000.0f;
        } else if (autoCursorHz_ >= 87.5e6 && autoCursorHz_ <= 108.0e6) {
            band.mode = DemodMode::WFM;
            band.bandwidthHz = 150000.0f;
        } else if (autoCursorHz_ >= 1088.0e6) {
            band.mode = DemodMode::AM;
            band.bandwidthHz = 2.0e6f;
            band.sampleRate = 2.048e6;
        } else {
            band.mode = DemodMode::NFM;
            band.bandwidthHz = 12500.0f;
        }
    }

    if (autoPhase_ == 0) {
        auto peaks = currentPeaks();
        // A wide FM carrier ripples across the detector threshold and otherwise
        // becomes dozens of separate dwell targets.
        const double mergeHz = band.mode == DemodMode::WFM ? 180000.0 : 6000.0;
        std::vector<SpectrumPeak> merged;
        for (const auto& p : peaks) {
            bool absorbed = false;
            for (auto& m : merged) {
                if (std::fabs(m.frequencyHz - p.frequencyHz) <= mergeHz) {
                    if (p.powerDb > m.powerDb) m = p;
                    absorbed = true;
                    break;
                }
            }
            if (!absorbed) merged.push_back(p);
        }
        peaks.swap(merged);
        dwellQueue_.clear();
        for (const auto& p : peaks) {
            if (p.frequencyHz < band.startHz - band.stepHz || p.frequencyHz > band.endHz + band.stepHz) continue;
            if (p.snrDb < seekSnrDb_) continue;
            if (isLockedOut(p.frequencyHz, lockouts_, 8000.0)) continue;
            ScanSignal s;
            s.frequencyHz = p.frequencyHz;
            // Digital channels are dial frequencies, not the offset FSK peak.
            if (std::fabs(p.frequencyHz - 14.085e6) < 4000.0) s.frequencyHz = 14.085e6;
            s.snrDb = p.snrDb;
            s.peakDbfs = p.powerDb;
            s.bandName = band.name;
            s.mode = band.mode;
            if (std::fabs(s.frequencyHz - 7.030e6) < 3000.0 || std::fabs(s.frequencyHz - 14.060e6) < 3000.0) {
                s.mode = DemodMode::CW;
            }
            if (std::fabs(s.frequencyHz - 14.085e6) < 2000.0) s.mode = DemodMode::USB;
            dwellQueue_.push_back(s);
        }
        dwellIndex_ = 0;
        if (!dwellQueue_.empty()) {
            autoPhase_ = 1;
            const auto& hit = dwellQueue_.front();
            auto cfg = demod();
            cfg.mode = hit.mode;
            setDemod(cfg);
            setVfo(hit.frequencyHz, true);
            autoWaitUntil_ = nowSec() + dwellSeconds(hit);
            return;
        }
    } else {
        if (dwellIndex_ < dwellQueue_.size()) {
            recordDwell(dwellQueue_[dwellIndex_]);
            ++dwellIndex_;
            if (dwellIndex_ < dwellQueue_.size()) {
                const auto& hit = dwellQueue_[dwellIndex_];
                auto cfg = demod();
                cfg.mode = hit.mode;
                setDemod(cfg);
                setVfo(hit.frequencyHz, true);
                autoWaitUntil_ = nowSec() + dwellSeconds(hit);
                return;
            }
        }
        autoPhase_ = 0;
    }

    autoCursorHz_ += sweepHopHz(band.sampleRate);
    const double span = std::max(1.0, band.endHz - band.startHz);
    const double doneBands = static_cast<double>(autoIndex_);
    autoProgress_ = static_cast<float>((doneBands + std::clamp((autoCursorHz_ - band.startHz) / span, 0.0, 1.0)) /
                                       static_cast<double>(autoBands_.size()));
    if (autoCursorHz_ > band.endHz) {
        ++autoIndex_;
        if (autoIndex_ >= autoBands_.size()) {
            finishAutomation();
            if (demoChain_) {
                demoChain_ = false;
                startDigitalHunt();
                demoChain_ = false;
                return;
            }
            if (continuousWatch_) {
                if (autoKind_ == "Full spectrum") startFullSpectrumScan();
                else startAllBandScan();
                continuousWatch_ = true;
                return;
            }
            autoActive_ = false;
            autoProgress_ = 1.0f;
            return;
        }
        autoCursorHz_ = autoBands_[autoIndex_].startHz;
        applySweepBand(autoBands_[autoIndex_], autoCursorHz_);
        autoWaitUntil_ = nowSec() + 0.08;
        return;
    }
    applySweepBand(band, autoCursorHz_);
    autoWaitUntil_ = nowSec() + 0.07;
}

}  // namespace nesdr
