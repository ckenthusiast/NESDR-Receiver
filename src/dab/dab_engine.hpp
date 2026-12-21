#pragma once

#include "dab/dab_bands.hpp"
#include "util/ring_buffer.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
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

// Owns the welle.io receiver. DAB runs only while the NESDR is connected in SDR mode.
class DabEngine {
public:
    DabEngine();
    ~DabEngine();

    DabEngine(const DabEngine&) = delete;
    DabEngine& operator=(const DabEngine&) = delete;

    void attach(RadioEngine* radio) { radio_ = radio; }

    bool enter();
    void leave(bool clearPending = true);
    bool active() const { return active_.load(); }
    void tuneBlock(const std::string& block);
    void playService(const std::string& label);
    void playServiceId(uint32_t sid, const std::string& fallbackLabel = {});
    // Plays immediately when this block is already tuned and the service is listed.
    // Otherwise queues the service and starts it from tick() once the ensemble arrives.
    void requestService(const std::string& block, uint32_t serviceId, const std::string& label);
    bool servicePending() const;
    std::string pendingBlock() const;
    std::string pendingLabel() const;
    // Test seam: publish a decoded ensemble without a dongle.
    void setServicesForTest(std::vector<DabServiceInfo> services);
    uint32_t lastPlayRequestId() const;
    void startScan();
    void stopScan();
    void tick();

    DabStatus status() const;
    std::vector<DabScanHit> scanHits() const;
    bool loadSavedScan();
    void setScanPath(std::filesystem::path path);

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
    void fulfillPendingService();
    void tickScan();
    void pushPcm(const int16_t* samples, size_t count, int rate, bool stereo);
    void saveScan() const;
    void setMessage(const std::string& text);

    RadioEngine* radio_ = nullptr;
    std::atomic<bool> active_{false};
    bool scanning_ = false;
    size_t scanIndex_ = 0;
    double scanWaitUntil_ = 0.0;
    std::string block_ = "12B";
    mutable std::mutex mu_;
    DabStatus status_{};
    bool pendingActive_ = false;
    std::string pendingBlock_;
    uint32_t pendingServiceId_ = 0;
    std::string pendingLabel_;
    uint32_t lastPlayRequestId_ = 0;
    uint32_t playingServiceId_ = 0;
    std::string playingFallbackLabel_;
    std::filesystem::path scanPath_;
    std::vector<DabScanHit> hits_;
    RingBuffer<float> audio_{48000};
};

}  // namespace nesdr
