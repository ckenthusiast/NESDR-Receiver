#include "dab/dab_engine.hpp"

#include "app/radio_engine.hpp"
#include "util/paths.hpp"

#include <nlohmann/json.hpp>

#include "radio-controller.h"
#include "radio-receiver.h"

#include <algorithm>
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

struct SimService {
    const char* label;
    const char* codec;
    int bitrate;
    int sub;
    uint32_t sid;
};

struct SimEnsemble {
    const char* block;
    const char* name;
    const char* eid;
    const char* area;
    const SimService* services;
    int count;
};

const SimService kBbc[] = {
    {"BBC Radio 1", "DAB+", 64, 1, 0xC221},
    {"BBC Radio 2", "DAB+", 64, 2, 0xC222},
    {"BBC Radio 3", "DAB", 192, 3, 0xC223},
    {"BBC Radio 4", "DAB", 128, 4, 0xC224},
    {"Radio 5 Live", "DAB+", 64, 5, 0xC225},
    {"Radio 5 Extra", "DAB+", 48, 6, 0xC228},
    {"BBC Radio 6Music", "DAB+", 64, 7, 0xC22B},
    {"BBC Radio 1Xtra", "DAB+", 64, 8, 0xC22A},
    {"BBC WorldService", "DAB+", 48, 9, 0xC238},
    {"BBC AsianNetwork", "DAB+", 64, 10, 0xC236},
    {"BBC Radio 4Extra", "DAB+", 64, 11, 0xC22C},
    {"BBC Radio1Anthms", "DAB+", 48, 12, 0xC22D},
    {"BBC Radio1Dance", "DAB+", 48, 13, 0xC229},
    {"BBC Radio3Unwind", "DAB+", 48, 14, 0xC22E},
};

const SimService kD1[] = {
    {"Classic FM", "DAB", 160, 1, 0xC2A1},
    {"Absolute Radio", "DAB+", 64, 2, 0xC1C0},
    {"talkSPORT", "DAB", 64, 3, 0xC0C0},
    {"Magic Radio", "DAB+", 64, 4, 0xC0C6},
    {"Heart 80s", "DAB+", 48, 5, 0xC1DC},
    {"Smooth UK", "DAB+", 64, 6, 0xC6C0},
    {"Radio X", "DAB+", 64, 7, 0xC4CD},
    {"Kiss", "DAB+", 64, 8, 0xC5C0},
    {"LBC", "DAB+", 64, 9, 0xC0C2},
    {"Heart UK", "DAB+", 64, 10, 0xCFD1},
    {"Capital UK", "DAB+", 64, 11, 0xC5DA},
    {"Kisstory", "DAB+", 48, 12, 0xCFE6},
    {"Gold Radio UK", "DAB+", 48, 13, 0xCEE8},
    {"LBC News", "DAB+", 48, 14, 0xC8EA},
    {"GB News Radio", "DAB+", 48, 15, 0xC4F0},
};

const SimService kSdl[] = {
    {"Jazz FM", "DAB+", 64, 1, 0xCAD7},
    {"Talk", "DAB+", 48, 2, 0xCAEB},
    {"talkSPORT2", "DAB+", 48, 3, 0xC1D8},
    {"Virgin Radio", "DAB+", 64, 4, 0xC3D8},
    {"Magic Classical", "DAB+", 64, 5, 0xCDE6},
    {"Planet Rock", "DAB+", 64, 6, 0xC7D8},
    {"Absolute 80s", "DAB+", 48, 7, 0xC8D8},
    {"Times Radio", "DAB+", 64, 8, 0xC0D8},
    {"Boom Radio UK", "DAB+", 48, 9, 0xC5EF},
    {"Kerrang!", "DAB+", 48, 10, 0xC6CF},
    {"Absolute Radio 90s", "DAB+", 48, 11, 0xCAC2},
    {"Premier Christian", "DAB+", 48, 12, 0xCCD8},
};

const SimEnsemble kSim[] = {
    {"12B", "BBC National DAB", "CE15", "UK", kBbc, static_cast<int>(sizeof(kBbc) / sizeof(kBbc[0]))},
    {"11D", "D1 National", "C181", "UK", kD1, static_cast<int>(sizeof(kD1) / sizeof(kD1[0]))},
    {"11A", "SDL National", "C1CE", "UK", kSdl, static_cast<int>(sizeof(kSdl) / sizeof(kSdl[0]))},
};

const SimEnsemble* simForBlock(const std::string& block) {
    for (const auto& e : kSim) {
        if (block == e.block) return &e;
    }
    return nullptr;
}

std::string simDls(const std::string& service, int index) {
    static const char* kLines[] = {
        "Now playing on %s",
        "%s — UK DAB multiplex",
        "Simulated DAB  |  Dynamic Label",
        "%s with news, music and travel",
    };
    char buf[160];
    std::snprintf(buf, sizeof(buf), kLines[index % 4], service.c_str());
    return buf;
}

}  // namespace

class DabIqInput : public InputInterface {
public:
    explicit DabIqInput(RadioEngine* radio) : radio_(radio) {}

    void setFrequency(int frequency) override {
        frequency_ = frequency;
        if (radio_) radio_->setDabCenter(static_cast<double>(frequency));
    }
    int getFrequency() const override { return frequency_; }
    bool is_ok() override { return radio_ && radio_->running() && radio_->dabCaptureActive(); }
    bool restart() override {
        stopped_ = false;
        return is_ok();
    }
    void stop() override { stopped_ = true; }
    void reset() override {}

    int32_t getSamples(DSPCOMPLEX* buffer, int32_t size) override {
        if (!radio_ || size <= 0) return 0;
        int32_t got = 0;
        const double deadline = nowSec() + 0.40;
        while (got < size && !stopped_.load()) {
            const size_t n = radio_->readDabIq(reinterpret_cast<Complex*>(buffer + got),
                                               static_cast<size_t>(size - got));
            got += static_cast<int32_t>(n);
            if (got >= size) break;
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
        return radio_ ? static_cast<int32_t>(radio_->dabIqAvailable()) : 0;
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

DabEngine::DabEngine() : impl_(new Impl(this)) {}

DabEngine::~DabEngine() {
    leave();
    delete impl_;
}

bool DabEngine::enter() {
    if (active_.load()) return true;
    if (!radio_) return false;
    if (!radio_->running() && !radio_->start()) return false;

    simulated_ = radio_->sourceKind() == SourceKind::Simulated || !radio_->hardwareConnected();
    const DabBlock* block = findDabBlock(block_);
    const double hz = block ? block->frequencyHz : 225648000;
    if (!radio_->beginDabCapture(hz)) return false;

    {
        std::lock_guard<std::mutex> lock(mu_);
        status_ = {};
        status_.active = true;
        status_.simulated = simulated_;
        status_.block = block_;
        status_.frequencyHz = static_cast<int>(hz);
        hits_.clear();
    }
    audio_.clear();
    active_ = true;
    simStarted_ = nowSec();
    simDlsAt_ = simStarted_;

    if (simulated_) {
        loadSimulatedEnsemble(block_);
        setMessage("Simulated DAB — no dongle decode, UK multiplex data");
    } else {
        startHardware();
        setMessage("DAB receiver running at 2.048 MS/s");
    }
    return true;
}

void DabEngine::leave() {
    if (!active_.load() && !radio_) return;
    scanning_ = false;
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
    if (simulated_) loadSimulatedEnsemble(block_);
    else tuneHardware(found->frequencyHz);
}

void DabEngine::loadSimulatedEnsemble(const std::string& block) {
    std::lock_guard<std::mutex> lock(mu_);
    status_.services.clear();
    status_.ensemble.clear();
    status_.eid.clear();
    status_.ensembleArea.clear();
    status_.serviceLabel.clear();
    status_.dls.clear();
    status_.tii.clear();
    status_.motStatus.clear();
    status_.motBytes.clear();
    const SimEnsemble* ens = simForBlock(block);
    if (!ens) {
        status_.synced = false;
        status_.signalPresent = false;
        status_.snrDb = 1.5f;
        status_.message = "No simulated multiplex on " + block;
        return;
    }
    status_.ensemble = ens->name;
    status_.eid = ens->eid;
    status_.ensembleArea = ens->area;
    status_.synced = true;
    status_.signalPresent = true;
    status_.snrDb = 16.0f;
    status_.signalDb = -42.0f;
    status_.tii = std::string("TII ") + ens->eid;
    for (int i = 0; i < ens->count; ++i) {
        DabServiceInfo s;
        s.serviceId = ens->services[i].sid;
        s.label = ens->services[i].label;
        s.codec = ens->services[i].codec;
        s.bitrateKbps = ens->services[i].bitrate;
        s.subchannelId = ens->services[i].sub;
        status_.services.push_back(std::move(s));
    }
    status_.message = "Simulated DAB";
}

void DabEngine::playService(const std::string& label) {
    DabServiceInfo chosen;
    {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto& s : status_.services) {
            if (s.label == label) {
                chosen = s;
                break;
            }
        }
    }
    if (chosen.serviceId == 0 && chosen.label.empty()) return;
    playServiceId(chosen.serviceId);
    if (simulated_) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.serviceLabel = chosen.label;
        status_.codec = chosen.codec;
        status_.bitrateKbps = chosen.bitrateKbps;
        status_.subchannelId = chosen.subchannelId;
        status_.dls = simDls(chosen.label, simDlsIndex_);
        status_.motStatus = "MOT Slideshow  image/jpeg  (simulated)";
        status_.motSubtype = 0x01;
        status_.audioRate = chosen.codec == "DAB" ? 48000 : 48000;
    }
}

void DabEngine::playServiceId(uint32_t sid) {
    if (simulated_ || !impl_->receiver_) {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto& s : status_.services) {
            if (s.serviceId == sid) {
                status_.serviceLabel = s.label;
                status_.codec = s.codec;
                status_.bitrateKbps = s.bitrateKbps;
                status_.subchannelId = s.subchannelId;
                break;
            }
        }
        return;
    }
    Service svc = impl_->receiver_->getService(sid);
    if (svc.serviceId == 0) return;
    impl_->receiver_->playSingleProgramme(*impl_, "", svc);
    refreshHardwareServices();
    std::lock_guard<std::mutex> lock(mu_);
    status_.serviceLabel = svc.serviceLabel.utf8_label();
    for (const auto& s : status_.services) {
        if (s.serviceId == sid) {
            status_.codec = s.codec;
            status_.bitrateKbps = s.bitrateKbps;
            status_.subchannelId = s.subchannelId;
        }
    }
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
    scanning_ = true;
    scanIndex_ = 0;
    scanWaitUntil_ = 0.0;
    hits_.clear();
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
        scanWaitUntil_ = t + (simulated_ ? 0.08 : 2.4);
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

void DabEngine::tickSimulated() {
    if (!simulated_ || !active_.load()) return;
    const double t = nowSec();
    std::lock_guard<std::mutex> lock(mu_);
    if (!status_.ensemble.empty()) {
        status_.synced = true;
        status_.signalPresent = true;
        status_.snrDb = 15.0f + 2.0f * std::sin(static_cast<float>(t) * 0.7f);
        status_.signalDb = -40.0f + status_.snrDb * 0.15f;
        status_.fibTotal = 200 + static_cast<int>(t - simStarted_) * 12;
        status_.fibErrors = static_cast<int>(t) % 17 == 0 ? 1 : 0;
        status_.frameErrors = 0;
        status_.rsErrors = status_.codec == "DAB+" ? 0 : 0;
        status_.aacErrors = 0;
    }
    if (!status_.serviceLabel.empty() && t - simDlsAt_ > 4.0) {
        simDlsIndex_++;
        simDlsAt_ = t;
        status_.dls = simDls(status_.serviceLabel, simDlsIndex_);
    }
    // Soft tone so the existing audio path has samples while a service is selected.
    if (!status_.serviceLabel.empty()) {
        float block[480];
        for (int i = 0; i < 480; ++i) {
            simPhase_ += 2.0f * 3.14159265f * 440.0f / 48000.0f;
            if (simPhase_ > 6.2831853f) simPhase_ -= 6.2831853f;
            block[i] = 0.04f * std::sin(simPhase_);
        }
        audio_.write(block, 480);
    }
}

void DabEngine::tick() {
    if (!active_.load()) return;
    if (simulated_) tickSimulated();
    else if (impl_->receiver_) {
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
        if (!impl_->message_.empty()) status_.message = impl_->message_;
        status_.signalDb = status_.snrDb - 60.0f;
    }
    tickScan();
}

DabStatus DabEngine::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    DabStatus s = status_;
    s.active = active_.load();
    s.simulated = simulated_;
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

void DabEngine::saveScan() const {
    nlohmann::json j = nlohmann::json::array();
    for (const auto& hit : hits_) {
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
    const auto path = configDir() / "dab_scan.json";
    std::ofstream out(path);
    if (out) out << j.dump(2);
}

}  // namespace nesdr
