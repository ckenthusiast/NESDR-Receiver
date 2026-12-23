#include "dab/dab_engine.hpp"

#include "app/radio_engine.hpp"
#include "util/paths.hpp"

#include <nlohmann/json.hpp>

#include "radio-controller.h"
#include "radio-receiver.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>
#include <thread>

namespace nesdr {
namespace {

double nowSec() {
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
}

std::string hexEid(uint16_t eid) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%04X", eid);
    return buf;
}

std::string trimLabel(std::string text) {
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    text.erase(text.begin(), std::find_if(text.begin(), text.end(), notSpace));
    text.erase(std::find_if(text.rbegin(), text.rend(), notSpace).base(), text.end());
    return text;
}

const DabServiceInfo* findService(const std::vector<DabServiceInfo>& services, uint32_t serviceId,
                                  const std::string& label) {
    if (serviceId != 0) {
        for (const auto& svc : services) {
            if (svc.serviceId == serviceId) return &svc;
        }
    }
    const std::string want = trimLabel(label);
    if (want.empty()) return nullptr;
    for (const auto& svc : services) {
        if (trimLabel(svc.label) == want) return &svc;
    }
    return nullptr;
}

}  // namespace

class DabIqInput : public InputInterface {
public:
    explicit DabIqInput(RadioEngine* radio) : radio_(radio) {}

    void setFrequency(int frequency) override {
        frequency_ = frequency;
        cachePos_ = 0;
        cacheLen_ = 0;
        if (radio_) radio_->setDabCenter(static_cast<double>(frequency));
    }
    int getFrequency() const override { return frequency_; }
    bool is_ok() override { return radio_ && radio_->running() && radio_->dabCaptureActive(); }
    bool restart() override {
        stopped_ = false;
        cachePos_ = 0;
        cacheLen_ = 0;
        return is_ok();
    }
    void stop() override { stopped_ = true; }
    void reset() override {
        cachePos_ = 0;
        cacheLen_ = 0;
    }

    int32_t getSamples(DSPCOMPLEX* buffer, int32_t size) override {
        if (!radio_ || size <= 0) return 0;
        int32_t got = 0;
        double deadline = -1.0;
        // Serve from a local block so the one-sample-at-a-time OFDM search does
        // not lock the shared IQ ring (and read the clock) for every sample.
        while (got < size && !stopped_.load()) {
            if (cachePos_ < cacheLen_) {
                const size_t n = std::min(static_cast<size_t>(size - got), cacheLen_ - cachePos_);
                std::copy(cache_.begin() + static_cast<long>(cachePos_),
                          cache_.begin() + static_cast<long>(cachePos_ + n), buffer + got);
                cachePos_ += n;
                got += static_cast<int32_t>(n);
                continue;
            }
            cachePos_ = 0;
            cacheLen_ = radio_->readDabIq(cache_.data(), cache_.size());
            if (cacheLen_ > 0) continue;
            if (deadline < 0.0) deadline = nowSec() + 0.40;
            if (nowSec() > deadline) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        return got;
    }

    std::vector<DSPCOMPLEX> getSpectrumSamples(int size) override {
        std::vector<DSPCOMPLEX> out(static_cast<size_t>(std::max(size, 0)));
        if (!out.empty()) {
            getSamples(out.data(), static_cast<int32_t>(out.size()));
        }
        return out;
    }

    int32_t getSamplesToRead() override {
        const size_t local = cacheLen_ - cachePos_;
        const size_t ring = radio_ ? radio_->dabIqAvailable() : 0;
        return static_cast<int32_t>(local + ring);
    }
    float setGain(int gain) override {
        if (radio_) radio_->setGainDb(static_cast<float>(gain));
        return getGain();
    }
    float getGain() const override { return radio_ ? radio_->gainDb() : 0.0f; }
    int getGainCount() override { return radio_ ? static_cast<int>(radio_->gainSteps().size()) : 0; }
    void setAgc(bool agc) override {
        if (radio_) radio_->setGainAuto(agc);
    }
    std::string getDescription() override { return "NESDR IQ bridge"; }

private:
    RadioEngine* radio_ = nullptr;
    int frequency_ = 225648000;
    std::atomic<bool> stopped_{false};
    std::vector<Complex> cache_ = std::vector<Complex>(16384);
    size_t cachePos_ = 0;
    size_t cacheLen_ = 0;
};

class DabEngine::Impl : public RadioControllerInterface, public ProgrammeHandlerInterface {
public:
    explicit Impl(DabEngine* owner) : owner_(owner) {}

    void onSNR(float snr) override { snr_.store(snr); }
    void onFrequencyCorrectorChange(int, int) override {}
    void onSyncChange(char isSync) override { synced_.store(isSync != 0); }
    void onSignalPresence(bool isSignal) override { signal_.store(isSignal); }
    void onServiceDetected(uint32_t) override { dirty_.store(true); }
    void onNewEnsemble(uint16_t eId) override {
        eid_.store(eId);
        dirty_.store(true);
    }
    void onSetEnsembleLabel(DabLabel& label) override {
        std::lock_guard<std::mutex> lock(textMu_);
        ensemble_ = label.utf8_label();
        dirty_.store(true);
    }
    void onDateTimeUpdate(const dab_date_time_t&) override {}
    void onFIBDecodeSuccess(bool crcCheckOk, const uint8_t*) override {
        fibTotal_.fetch_add(1);
        if (!crcCheckOk) fibErrors_.fetch_add(1);
    }
    void onNewImpulseResponse(std::vector<float>&&) override {}
    void onConstellationPoints(std::vector<DSPCOMPLEX>&&) override {}
    void onNewNullSymbol(std::vector<DSPCOMPLEX>&&) override {}
    void onTIIMeasurement(tii_measurement_t&& m) override {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "TII %d/%d  err %.2f", m.comb, m.pattern, m.error);
        std::lock_guard<std::mutex> lock(textMu_);
        tii_ = buf;
    }
    void onMessage(message_level_t, const std::string& text, const std::string& text2) override {
        std::lock_guard<std::mutex> lock(textMu_);
        message_ = text2.empty() ? text : text + " " + text2;
    }

    void onFrameErrors(int frameErrors) override { frameErrors_.store(frameErrors); }
    void onNewAudio(std::vector<int16_t>&& audioData, int sampleRate, const std::string& mode) override {
        audioRate_.store(sampleRate);
        {
            std::lock_guard<std::mutex> lock(textMu_);
            audioMode_ = mode;
        }
        // decoder_adapter always upmixes programme audio to interleaved stereo.
        owner_->pushPcm(audioData.data(), audioData.size(), sampleRate, true);
    }
    void onRsErrors(bool, int numCorrectedErrors) override { rsErrors_.store(numCorrectedErrors); }
    void onAacErrors(int aacErrors) override { aacErrors_.store(aacErrors); }
    void onNewDynamicLabel(const std::string& label) override {
        std::lock_guard<std::mutex> lock(textMu_);
        dls_ = label;
    }
    void onMOT(const mot_file_t& mot_file) override {
        std::lock_guard<std::mutex> lock(textMu_);
        motBytes_ = mot_file.data;
        motSubtype_ = mot_file.content_sub_type;
        const char* kind = mot_file.content_sub_type == 0x01   ? "JPEG"
                           : mot_file.content_sub_type == 0x03 ? "PNG"
                                                               : "MOT";
        motStatus_ = std::string("MOT Slideshow  ") + kind + "  " + mot_file.content_name;
    }
    void onPADLengthError(size_t, size_t) override {}

    DabEngine* owner_ = nullptr;
    std::unique_ptr<DabIqInput> input_;
    std::unique_ptr<RadioReceiver> receiver_;
    std::atomic<float> snr_{0.0f};
    std::atomic<bool> synced_{false};
    std::atomic<bool> signal_{false};
    std::atomic<int> fibErrors_{0};
    std::atomic<int> fibTotal_{0};
    std::atomic<int> frameErrors_{0};
    std::atomic<int> rsErrors_{0};
    std::atomic<int> aacErrors_{0};
    std::atomic<int> audioRate_{48000};
    std::atomic<uint16_t> eid_{0};
    std::atomic<bool> dirty_{false};
    std::mutex textMu_;
    std::string ensemble_;
    std::string dls_;
    std::string tii_;
    std::string motStatus_;
    std::string message_;
    std::string audioMode_;
    std::vector<uint8_t> motBytes_;
    int motSubtype_ = 0;
};

DabEngine::DabEngine() : impl_(new Impl(this)) { scanPath_ = configDir() / "dab_scan.json"; }

void DabEngine::setScanPath(std::filesystem::path path) { scanPath_ = std::move(path); }

DabEngine::~DabEngine() {
    leave();
    delete impl_;
}

bool DabEngine::enter() {
    if (active_.load()) return true;
    if (!radio_) return false;

    {
        std::lock_guard<std::mutex> lock(mu_);
        if (pendingActive_ && !pendingBlock_.empty()) block_ = pendingBlock_;
    }
    const DabBlock* block = findDabBlock(block_);
    const double hz = block ? block->frequencyHz : 225648000;
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_ = {};
        status_.active = true;
        status_.block = block_;
        status_.frequencyHz = static_cast<int>(hz);
    }
    audio_.clear();
    active_ = true;

    if (!radio_->hardwareConnected()) {
        setMessage("Connect NESDR SMArt v5 to receive DAB / DAB+");
        return true;
    }
    if (!radio_->beginDabCapture(hz)) {
        setMessage("Connect NESDR SMArt v5 to receive DAB / DAB+");
        return true;
    }
    startHardware();
    setMessage("DAB receiver running at 2.048 MS/s");
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (pendingActive_) {
            status_.message = "Tuning " + pendingBlock_ + " — waiting for " +
                              (pendingLabel_.empty() ? "station" : pendingLabel_) + "...";
        }
    }
    return true;
}

void DabEngine::leave(bool clearPending) {
    if (!active_.load() && !radio_) return;
    scanning_ = false;
    if (clearPending) {
        std::lock_guard<std::mutex> lock(mu_);
        pendingActive_ = false;
        pendingBlock_.clear();
        pendingServiceId_ = 0;
        pendingLabel_.clear();
        playingServiceId_ = 0;
        playingFallbackLabel_.clear();
    }
    stopHardware();
    if (radio_ && radio_->dabCaptureActive()) radio_->endDabCapture();
    active_ = false;
    std::lock_guard<std::mutex> lock(mu_);
    status_.active = false;
    status_.scanning = false;
}

void DabEngine::startHardware() {
    stopHardware();
    impl_->input_ = std::make_unique<DabIqInput>(radio_);
    RadioReceiverOptions options;
    options.decodeTII = true;
    impl_->receiver_ = std::make_unique<RadioReceiver>(*impl_, *impl_->input_, options, 1);
    const DabBlock* block = findDabBlock(block_);
    impl_->input_->setFrequency(block ? block->frequencyHz : 225648000);
    impl_->receiver_->restart(false);
}

void DabEngine::stopHardware() {
    if (impl_->receiver_) {
        impl_->receiver_->stop();
        impl_->receiver_.reset();
    }
    if (impl_->input_) {
        impl_->input_->stop();
        impl_->input_.reset();
    }
}

void DabEngine::tuneHardware(int frequencyHz) {
    if (!impl_->receiver_ || !impl_->input_) return;
    impl_->receiver_->stop();
    impl_->input_->setFrequency(frequencyHz);
    impl_->receiver_->restart(false);
}

void DabEngine::tuneBlock(const std::string& block) {
    const DabBlock* found = findDabBlock(block);
    if (!found) return;
    block_ = found->name;
    if (!active_.load()) return;
    if (radio_) radio_->setDabCenter(found->frequencyHz);
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_.block = block_;
        status_.frequencyHz = found->frequencyHz;
        status_.services.clear();
        status_.ensemble.clear();
        status_.eid.clear();
        status_.serviceLabel.clear();
        status_.dls.clear();
        status_.synced = false;
    }
    if (radio_ && radio_->hardwareConnected()) tuneHardware(found->frequencyHz);
}

void DabEngine::playService(const std::string& label) {
    DabServiceInfo chosen;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (const DabServiceInfo* found = findService(status_.services, 0, label)) chosen = *found;
    }
    if (chosen.serviceId == 0 && chosen.label.empty()) return;
    playServiceId(chosen.serviceId);
}

void DabEngine::playServiceId(uint32_t sid, const std::string& fallbackLabel) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        lastPlayRequestId_ = sid;
    }
    std::string liveLabel;
    if (impl_->receiver_) {
        Service svc = impl_->receiver_->getService(sid);
        if (svc.serviceId == 0) return;
        impl_->receiver_->playSingleProgramme(*impl_, "", svc);
        refreshHardwareServices();
        liveLabel = trimLabel(svc.serviceLabel.utf8_label());
    }
    std::lock_guard<std::mutex> lock(mu_);
    if (liveLabel.empty()) {
        for (const auto& s : status_.services) {
            if (s.serviceId == sid) {
                liveLabel = trimLabel(s.label);
                break;
            }
        }
    }
    const std::string fallback = trimLabel(fallbackLabel.empty() ? playingFallbackLabel_ : fallbackLabel);
    if (liveLabel.empty()) liveLabel = fallback;
    playingServiceId_ = sid;
    if (!fallback.empty()) playingFallbackLabel_ = fallback;
    else if (!liveLabel.empty()) playingFallbackLabel_ = liveLabel;
    status_.serviceLabel = liveLabel;
    status_.message = liveLabel.empty() ? std::string() : ("Playing " + liveLabel);
    for (const auto& s : status_.services) {
        if (s.serviceId == sid) {
            status_.codec = s.codec;
            status_.bitrateKbps = s.bitrateKbps;
            status_.subchannelId = s.subchannelId;
        }
    }
}

void DabEngine::requestService(const std::string& block, uint32_t serviceId, const std::string& label) {
    if (!active_.load() && !enter()) return;
    const std::string wantBlock = block.empty() ? block_ : block;
    const std::string wantLabel = trimLabel(label);
    DabStatus snap = status();
    if (snap.block == wantBlock) {
        if (const DabServiceInfo* found = findService(snap.services, serviceId, wantLabel)) {
            {
                std::lock_guard<std::mutex> lock(mu_);
                pendingActive_ = false;
                pendingBlock_.clear();
                pendingServiceId_ = 0;
                pendingLabel_.clear();
            }
            playServiceId(found->serviceId, wantLabel);
            return;
        }
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        pendingActive_ = true;
        pendingBlock_ = wantBlock;
        pendingServiceId_ = serviceId;
        pendingLabel_ = wantLabel;
        status_.message = "Tuning " + wantBlock + " — waiting for " + (wantLabel.empty() ? "station" : wantLabel) + "...";
    }
    if (snap.block != wantBlock) tuneBlock(wantBlock);
}

bool DabEngine::servicePending() const {
    std::lock_guard<std::mutex> lock(mu_);
    return pendingActive_;
}

std::string DabEngine::pendingBlock() const {
    std::lock_guard<std::mutex> lock(mu_);
    return pendingBlock_;
}

std::string DabEngine::pendingLabel() const {
    std::lock_guard<std::mutex> lock(mu_);
    return pendingLabel_;
}

void DabEngine::setServicesForTest(std::vector<DabServiceInfo> services) {
    std::lock_guard<std::mutex> lock(mu_);
    status_.services = std::move(services);
    status_.block = block_;
}

uint32_t DabEngine::lastPlayRequestId() const {
    std::lock_guard<std::mutex> lock(mu_);
    return lastPlayRequestId_;
}

void DabEngine::fulfillPendingService() {
    std::string block;
    uint32_t serviceId = 0;
    std::string label;
    std::vector<DabServiceInfo> services;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!pendingActive_) return;
        if (status_.block != pendingBlock_) return;
        block = pendingBlock_;
        serviceId = pendingServiceId_;
        label = pendingLabel_;
        services = status_.services;
    }
    const DabServiceInfo* found = findService(services, serviceId, label);
    if (!found) return;
    const uint32_t sid = found->serviceId;
    const std::string live = trimLabel(found->label);
    {
        std::lock_guard<std::mutex> lock(mu_);
        pendingActive_ = false;
        pendingBlock_.clear();
        pendingServiceId_ = 0;
        pendingLabel_.clear();
        playingFallbackLabel_ = live.empty() ? label : live;
    }
    playServiceId(sid, live.empty() ? label : live);
    (void)block;
}

void DabEngine::refreshHardwareServices() {
    if (!impl_->receiver_) return;
    std::vector<DabServiceInfo> services;
    for (const Service& svc : impl_->receiver_->getServiceList()) {
        if (!impl_->receiver_->serviceHasAudioComponent(svc)) continue;
        DabServiceInfo info;
        info.serviceId = svc.serviceId;
        info.label = svc.serviceLabel.utf8_label();
        auto comps = impl_->receiver_->getComponents(svc);
        for (const auto& sc : comps) {
            if (sc.transportMode() != TransportMode::Audio) continue;
            info.codec = sc.audioType() == AudioServiceComponentType::DABPlus ? "DAB+" : "DAB";
            info.subchannelId = sc.subchannelId;
            Subchannel sub = impl_->receiver_->getSubchannel(sc);
            if (sub.valid()) info.bitrateKbps = sub.bitrate();
            break;
        }
        services.push_back(std::move(info));
    }
    std::string ensemble;
    {
        std::lock_guard<std::mutex> lock(impl_->textMu_);
        ensemble = impl_->ensemble_;
    }
    if (ensemble.empty()) ensemble = impl_->receiver_->getEnsembleLabel().utf8_label();
    std::lock_guard<std::mutex> lock(mu_);
    status_.services = std::move(services);
    status_.ensemble = ensemble;
    const uint16_t eid = impl_->receiver_->getEnsembleId();
    if (eid != 0) status_.eid = hexEid(eid);
}

void DabEngine::startScan() {
    if (!active_.load() && !enter()) return;
    if (!radio_ || !radio_->hardwareConnected() || !impl_->receiver_) {
        scanning_ = false;
        setMessage("Connect NESDR SMArt v5 to receive DAB / DAB+");
        std::lock_guard<std::mutex> lock(mu_);
        status_.scanning = false;
        status_.scanProgress = 0.0f;
        return;
    }
    scanning_ = true;
    scanIndex_ = 0;
    scanWaitUntil_ = 0.0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        hits_.clear();
        pendingActive_ = false;
        pendingBlock_.clear();
        pendingServiceId_ = 0;
        pendingLabel_.clear();
    }
    std::lock_guard<std::mutex> lock(mu_);
    status_.scanning = true;
    status_.scanProgress = 0.0f;
}

void DabEngine::stopScan() {
    scanning_ = false;
    std::lock_guard<std::mutex> lock(mu_);
    status_.scanning = false;
}

void DabEngine::tickScan() {
    if (!scanning_) return;
    const auto& blocks = dabBandIII();
    if (scanIndex_ >= blocks.size()) {
        scanning_ = false;
        saveScan();
        std::lock_guard<std::mutex> lock(mu_);
        status_.scanning = false;
        status_.scanProgress = 1.0f;
        status_.message = "Band III scan complete";
        return;
    }
    const double t = nowSec();
    if (scanWaitUntil_ <= 0.0) {
        tuneBlock(blocks[scanIndex_].name);
        scanWaitUntil_ = t + 2.4;
        return;
    }
    if (t < scanWaitUntil_) return;

    DabStatus snap = status();
    if (!snap.ensemble.empty() || !snap.services.empty()) {
        DabScanHit hit;
        hit.block = blocks[scanIndex_].name;
        hit.frequencyHz = blocks[scanIndex_].frequencyHz;
        hit.ensemble = snap.ensemble;
        hit.eid = snap.eid;
        hit.services = snap.services;
        hits_.push_back(std::move(hit));
    }
    ++scanIndex_;
    scanWaitUntil_ = 0.0;
    std::lock_guard<std::mutex> lock(mu_);
    status_.scanProgress = static_cast<float>(scanIndex_) / static_cast<float>(blocks.size());
}

void DabEngine::tick() {
    if (!active_.load()) return;
    if (impl_->receiver_) {
        refreshHardwareServices();
        std::lock_guard<std::mutex> lock(mu_);
        status_.snrDb = impl_->snr_.load();
        status_.synced = impl_->synced_.load();
        status_.signalPresent = impl_->signal_.load();
        status_.fibErrors = impl_->fibErrors_.load();
        status_.fibTotal = impl_->fibTotal_.load();
        status_.frameErrors = impl_->frameErrors_.load();
        status_.rsErrors = impl_->rsErrors_.load();
        status_.aacErrors = impl_->aacErrors_.load();
        status_.audioRate = impl_->audioRate_.load();
        std::lock_guard<std::mutex> text(impl_->textMu_);
        if (!impl_->ensemble_.empty()) status_.ensemble = impl_->ensemble_;
        status_.dls = impl_->dls_;
        status_.tii = impl_->tii_;
        status_.motStatus = impl_->motStatus_;
        status_.motBytes = impl_->motBytes_;
        status_.motSubtype = impl_->motSubtype_;
        if (!impl_->message_.empty() && playingServiceId_ == 0) status_.message = impl_->message_;
        status_.signalDb = status_.snrDb - 60.0f;
        if (playingServiceId_ != 0) {
            for (const auto& svc : status_.services) {
                if (svc.serviceId != playingServiceId_) continue;
                const std::string live = trimLabel(svc.label);
                if (!live.empty()) {
                    status_.serviceLabel = live;
                    status_.message = "Playing " + live;
                } else if (status_.serviceLabel.empty() && !playingFallbackLabel_.empty()) {
                    status_.serviceLabel = playingFallbackLabel_;
                    status_.message = "Playing " + playingFallbackLabel_;
                }
                break;
            }
        }
    }
    fulfillPendingService();
    if (!impl_->receiver_) {
        std::lock_guard<std::mutex> lock(mu_);
        if (playingServiceId_ != 0) {
            for (const auto& svc : status_.services) {
                if (svc.serviceId != playingServiceId_) continue;
                const std::string live = trimLabel(svc.label);
                if (!live.empty()) {
                    status_.serviceLabel = live;
                    status_.message = "Playing " + live;
                }
                break;
            }
        }
    }
    tickScan();
}

DabStatus DabEngine::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    DabStatus s = status_;
    s.active = active_.load();
    s.scanning = scanning_;
    return s;
}

std::vector<DabScanHit> DabEngine::scanHits() const {
    std::lock_guard<std::mutex> lock(mu_);
    return hits_;
}

void DabEngine::setMessage(const std::string& text) {
    std::lock_guard<std::mutex> lock(mu_);
    status_.message = text;
}

void DabEngine::ingestPcm(const int16_t* samples, size_t count, int sampleRate, bool stereo) {
    pushPcm(samples, count, sampleRate, stereo);
}

void DabEngine::pushPcm(const int16_t* samples, size_t count, int rate, bool stereo) {
    if (!samples || count == 0) return;
    std::vector<int16_t> mono;
    if (stereo && count >= 2) {
        count -= count % 2;
        mono.resize(count / 2);
        for (size_t i = 0; i < mono.size(); ++i) {
            const int mix = static_cast<int>(samples[i * 2]) + static_cast<int>(samples[i * 2 + 1]);
            mono[i] = static_cast<int16_t>(mix / 2);
        }
    } else {
        mono.assign(samples, samples + count);
    }
    auto resampled = resampleTo48k(mono, rate > 0 ? rate : 48000);
    std::vector<float> out(resampled.size());
    for (size_t i = 0; i < resampled.size(); ++i) out[i] = resampled[i] / 32768.0f;
    audio_.write(out.data(), out.size());
}

std::vector<int16_t> DabEngine::resampleTo48k(const std::vector<int16_t>& in, int inRate) {
    if (in.empty()) return {};
    if (inRate == 48000 || inRate <= 0) return in;
    const double ratio = 48000.0 / static_cast<double>(inRate);
    const size_t outN = static_cast<size_t>(std::llround(static_cast<double>(in.size()) * ratio));
    std::vector<int16_t> out(outN);
    for (size_t i = 0; i < outN; ++i) {
        const double src = static_cast<double>(i) / ratio;
        const size_t i0 = static_cast<size_t>(src);
        const size_t i1 = std::min(i0 + 1, in.size() - 1);
        const double frac = src - static_cast<double>(i0);
        const double sample = in[std::min(i0, in.size() - 1)] * (1.0 - frac) + in[i1] * frac;
        out[i] = static_cast<int16_t>(std::clamp(sample, -32768.0, 32767.0));
    }
    return out;
}

size_t DabEngine::pullAudio(float* out, size_t n) {
    const size_t got = audio_.read(out, n);
    if (got < n) std::fill(out + got, out + n, 0.0f);
    float volume = 0.7f;
    bool mute = false;
    if (radio_) {
        const auto cfg = radio_->demod();
        volume = cfg.volume;
        mute = cfg.mute;
    }
    for (size_t i = 0; i < n; ++i) out[i] = mute ? 0.0f : out[i] * volume;
    return got;
}

namespace {

std::vector<DabScanHit> dedupeScanHits(std::vector<DabScanHit> hits) {
    std::vector<DabScanHit> unique;
    for (auto& hit : hits) {
        if (hit.block.empty()) continue;
        auto found = std::find_if(unique.begin(), unique.end(), [&](const DabScanHit& row) { return row.block == hit.block; });
        if (found == unique.end()) {
            unique.push_back(std::move(hit));
            continue;
        }
        if (hit.services.size() >= found->services.size()) *found = std::move(hit);
    }
    return unique;
}

}  // namespace

bool DabEngine::loadSavedScan() {
    const auto path = scanPath_.empty() ? (configDir() / "dab_scan.json") : scanPath_;
    std::ifstream in(path);
    if (!in) return false;
    try {
        nlohmann::json j;
        in >> j;
        if (!j.is_array()) return false;
        std::vector<DabScanHit> loaded;
        for (const auto& item : j) {
            DabScanHit hit;
            hit.block = item.value("block", std::string());
            hit.frequencyHz = item.value("frequency_hz", 0);
            hit.ensemble = item.value("ensemble", std::string());
            hit.eid = item.value("eid", std::string());
            if (item.contains("services") && item["services"].is_array()) {
                for (const auto& svc : item["services"]) {
                    DabServiceInfo info;
                    info.label = svc.value("label", std::string());
                    info.codec = svc.value("codec", std::string());
                    info.bitrateKbps = svc.value("bitrate", 0);
                    info.subchannelId = svc.value("subchannel", -1);
                    info.serviceId = svc.value("sid", 0u);
                    if (!info.label.empty()) hit.services.push_back(std::move(info));
                }
            }
            if (!hit.block.empty()) loaded.push_back(std::move(hit));
        }
        loaded = dedupeScanHits(std::move(loaded));
        std::lock_guard<std::mutex> lock(mu_);
        if (hits_.empty()) hits_ = std::move(loaded);
        return !hits_.empty();
    } catch (...) {
        return false;
    }
}

void DabEngine::saveScan() const {
    const auto hits = dedupeScanHits(hits_);
    nlohmann::json j = nlohmann::json::array();
    for (const auto& hit : hits) {
        nlohmann::json item;
        item["block"] = hit.block;
        item["frequency_hz"] = hit.frequencyHz;
        item["ensemble"] = hit.ensemble;
        item["eid"] = hit.eid;
        item["services"] = nlohmann::json::array();
        for (const auto& s : hit.services) {
            item["services"].push_back({{"label", s.label},
                                        {"codec", s.codec},
                                        {"bitrate", s.bitrateKbps},
                                        {"subchannel", s.subchannelId},
                                        {"sid", s.serviceId}});
        }
        j.push_back(std::move(item));
    }
    const auto path = scanPath_.empty() ? (configDir() / "dab_scan.json") : scanPath_;
    std::ofstream out(path);
    if (out) out << j.dump(2);
}

}  // namespace nesdr
