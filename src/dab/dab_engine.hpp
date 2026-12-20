#pragma once

#include "dab/dab_bands.hpp"
#include "util/ring_buffer.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace nesdr {

class RadioEngine;

struct DabServiceInfo {
    uint32_t serviceId = 0;
    std::string label;
    std::string codec;  // "DAB" or "DAB+"
    int bitrateKbps = 0;
    int subchannelId = -1;
};

struct DabScanHit {
    std::string block;
    int frequencyHz = 0;
    std::string ensemble;
    std::string eid;
    std::vector<DabServiceInfo> services;
};

struct DabStatus {
    bool active = false;
    bool simulated = false;
    bool scanning = false;
    float scanProgress = 0.0f;
    std::string block;
    int frequencyHz = 0;
    float snrDb = 0.0f;
    float signalDb = -120.0f;
    bool synced = false;
    bool signalPresent = false;
    int fibErrors = 0;
    int fibTotal = 0;
    int frameErrors = 0;
    int rsErrors = 0;
    int aacErrors = 0;
    std::string ensemble;
    std::string eid;
    std::string ensembleArea;
    std::string serviceLabel;
    std::string codec;
    int bitrateKbps = 0;
    int subchannelId = -1;
    std::string dls;
    std::string tii;
    std::string motStatus;
    std::string message;
    int audioRate = 48000;
    std::vector<DabServiceInfo> services;
    std::vector<uint8_t> motBytes;
    int motSubtype = 0;
};

// Owns the welle.io receiver on hardware, and a clearly badged simulated
// Band III experience when the radio is running without a dongle.
class DabEngine {
public:
    DabEngine();
    ~DabEngine();

    DabEngine(const DabEngine&) = delete;
    DabEngine& operator=(const DabEngine&) = delete;

    void attach(RadioEngine* radio) { radio_ = radio; }

    bool enter();
    void leave();
    bool active() const { return active_.load(); }
    bool simulated() const { return simulated_; }

    void tuneBlock(const std::string& block);
    void playService(const std::string& label);
    void playServiceId(uint32_t sid);
    void startScan();
    void stopScan();
    void tick();

    DabStatus status() const;
    std::vector<DabScanHit> scanHits() const;

    // 48 kHz mono float, already resampled from 48/32/24 kHz programme audio.
    size_t pullAudio(float* out, size_t n);

    // welle onNewAudio delivers interleaved programme PCM. Stereo frames are
    // downmixed, resampled to 48 kHz, and written to the playback ring.
    void ingestPcm(const int16_t* samples, size_t count, int sampleRate, bool stereo);

    static std::vector<int16_t> resampleTo48k(const std::vector<int16_t>& in, int inRate);

private:
    struct Impl;
    Impl* impl_;

    void startHardware();
    void stopHardware();
    void tuneHardware(int frequencyHz);
    void refreshHardwareServices();
    void loadSimulatedEnsemble(const std::string& block);
    void tickSimulated();
    void tickScan();
    void pushPcm(const int16_t* samples, size_t count, int rate, bool stereo);
    void saveScan() const;
    void setMessage(const std::string& text);

    RadioEngine* radio_ = nullptr;
    std::atomic<bool> active_{false};
    bool simulated_ = false;
    bool scanning_ = false;
    size_t scanIndex_ = 0;
    double scanWaitUntil_ = 0.0;
    std::string block_ = "12B";
    mutable std::mutex mu_;
    DabStatus status_{};
    std::vector<DabScanHit> hits_;
    RingBuffer<float> audio_{48000};
    double simStarted_ = 0.0;
    int simDlsIndex_ = 0;
    double simDlsAt_ = 0.0;
    float simPhase_ = 0.0f;
};

}  // namespace nesdr
