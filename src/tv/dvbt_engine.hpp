#pragma once

#include "tv/mpeg_ts.hpp"
#include "util/ring_buffer.hpp"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/types.h>
#endif

namespace nesdr {

#if defined(_WIN32) || defined(__linux__)
class Rtl2832uUsbDvbt;
#endif
#ifdef _WIN32
class WinBdaTuner;
#endif

struct DvbtRfChannel {
    int channel = 0;
    double centerHz = 0.0;
    int bandwidthHz = 8000000;
    bool vhf = false;
};

struct DvbtService {
    int channel = 0;
    double frequencyHz = 0.0;
    uint16_t serviceId = 0;
    uint16_t videoPid = 0;
    uint16_t audioPid = 0;
    int lcn = 0;
    std::string name;
    std::string provider;
    std::string multiplex;
};

struct DvbtStatus {
    bool active = false;
    bool frontendReady = false;
    bool scanning = false;
    bool locked = false;
    bool playing = false;
    float scanProgress = 0.0f;
    int channel = 0;
    double frequencyHz = 0.0;
    float signalDb = -120.0f;
    float snrDb = 0.0f;
    uint32_t ber = 0;
    uint32_t uncorrected = 0;
    bool hasSignal = false;
    bool hasCarrier = false;
    bool hasViterbi = false;
    bool hasSync = false;
    bool hasLock = false;
    std::string scanLine;
    std::string playingName;
    std::string message;
    std::string driverStatus;
};

const std::vector<DvbtRfChannel>& dvbtChannelTable();
const DvbtRfChannel* findDvbtChannel(int channel);

class DvbtEngine {
public:
    DvbtEngine();
    ~DvbtEngine();

    DvbtEngine(const DvbtEngine&) = delete;
    DvbtEngine& operator=(const DvbtEngine&) = delete;

    void setStorePath(std::filesystem::path path);
    bool enter();
    void leave();
    bool active() const { return active_.load(); }
    bool frontendReady() const;

    void startScan(bool includeVhf);
    void stopScan();
    void tick();
    // Scan lock waits follow scanning_. Playback lock waits follow playStop_.
    // stopPlayback() before a scan must not cancel tuning.
    bool lockWaitCancelled(bool forScan) const;
    // Applies the same stop/scan flags startScan() sets after playback stops.
    void armScanFlagsForTest();

    bool play(const std::string& name);
    void stopPlayback();
    bool popOut();
    // Feeds a recorded transport stream through the same ffmpeg pipes as live DVB-T.
    bool playMpegTsFile(const std::filesystem::path& path, uint16_t serviceId);

    DvbtStatus status() const;
    std::vector<DvbtService> services() const;

    // Latest decoded frame, RGB24. Returns false if no frame is ready.
    bool copyFrame(std::vector<uint8_t>& rgb, int& width, int& height);
    uint64_t frameSeq() const;

    size_t pullAudio(float* out, size_t n);
    void setVolume(float volume, bool mute);

    bool loadChannels();
    bool saveChannels() const;
    // When the saved list is empty, restore DVB-T rows from quick_list.json.
    bool seedFromQuickList(const std::filesystem::path& quickListPath);
    // Replaces the saved list only when the finished scan found at least one channel.
    void commitScanResults(std::vector<DvbtService> found);

private:
    void scanLoop(bool includeVhf);
    void playbackLoop();
    void decodeLoop(int tsFd, uint16_t serviceId, bool closeTsFd, bool loopFile);
#ifdef _WIN32
    void decodeLoopWin(uint16_t serviceId, bool audioOnly);
    std::filesystem::path winPlaybackFile_;
    uint16_t winPlaybackFileSid_ = 0;
    bool winPlaybackFileAudioOnly_ = false;
#endif
    void reapPopOut();
    void stopPopOut();
    bool tuneHardware(const DvbtRfChannel& ch, bool forScan);
    bool readHardwareStats(DvbtStatus& st);
    void closeHardware();
    void closeHardwareLocked();
    bool collectSi(int dwellMs, std::vector<DvbtService>& found);
    std::filesystem::path storePath_;
    std::atomic<bool> active_{false};
    std::atomic<bool> scanning_{false};
    std::atomic<bool> playing_{false};
    mutable std::mutex mu_;
    DvbtStatus status_{};
    std::vector<DvbtService> services_;
    std::thread scanThread_;
    std::thread playThread_;
    std::atomic<bool> playStop_{false};

    std::vector<uint8_t> frame_;
    int frameW_ = 640;
    int frameH_ = 360;
    uint64_t frameSeq_ = 0;
    uint64_t frameSeen_ = 0;
    RingBuffer<float> audio_{48000};
    std::atomic<float> volume_{0.7f};
    std::atomic<bool> mute_{false};
    std::atomic<bool> pipePlayback_{false};
#ifdef __linux__
    mutable std::mutex hwMu_;
    std::unique_ptr<Rtl2832uUsbDvbt> usbTuner_;
    bool usingUsbTuner_ = false;
    int frontendFd_ = -1;
    int demuxFd_ = -1;
    int dvrFd_ = -1;
    std::atomic<pid_t> ffmpegPid_{-1};
    std::atomic<pid_t> popPid_{-1};
#elif defined(_WIN32)
    mutable std::mutex hwMu_;
    std::unique_ptr<Rtl2832uUsbDvbt> usbTuner_;
    std::unique_ptr<WinBdaTuner> winTuner_;
    bool usingUsbTuner_ = false;
    std::atomic<void*> winFfmpegProc_{nullptr};
#endif
};

}  // namespace nesdr
