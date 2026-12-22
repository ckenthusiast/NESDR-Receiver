#pragma once

#ifdef _WIN32

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace nesdr {

struct WinBdaTunerInfo {
    std::string friendlyName;
    bool preferred = false;
};

struct WinBdaStats {
    bool hasSignal = false;
    bool hasCarrier = false;
    bool hasViterbi = false;
    bool hasSync = false;
    bool hasLock = false;
    float signalDb = -120.0f;
    float snrDb = 0.0f;
};

// Enumerates DirectShow BDA network tuners (KSCATEGORY_BDA_NETWORK_TUNER).
std::vector<WinBdaTunerInfo> winBdaEnumerateTuners();

// Returns true iff at least one real BDA network tuner is present (short-TTL cached).
bool winBdaTunerPresent(bool forceRefresh = false);

// Returns the preferred BDA tuner's friendly name (preferring Realtek/RTL2832U/DVB-T).
std::string winBdaPreferredTunerName(bool forceRefresh = false);

// Returns true if an RTL2832U USB device (e.g. VID_0BDA&PID_2838) is present on the bus.
bool winRtlUsbDevicePresent(bool forceRefresh = false);

// Launches a bundled driver helper (e.g. zadig.exe or install-bda-driver.cmd).
bool winLaunchDriverHelper(const std::string& relativePath, bool elevate, std::string& message);

// Locates an executable (e.g. "ffmpeg.exe" or "ffplay.exe") next to the app or on PATH.
std::string winFindExecutable(const std::string& exeName);

// Real DirectShow BDA DVB-T tuner + raw MPEG-2 TS capture graph.
class WinBdaTuner {
public:
    WinBdaTuner();
    ~WinBdaTuner();

    WinBdaTuner(const WinBdaTuner&) = delete;
    WinBdaTuner& operator=(const WinBdaTuner&) = delete;

    // Builds the BDA graph, tunes to centerHz (Hz) / bandwidthHz (Hz), runs the graph,
    // and waits up to 1800 ms for lock or live TS packets unless cancelled() returns true.
    bool openAndTune(double centerHz, int bandwidthHz, const std::function<bool()>& cancelled);

    // Reads real signal statistics via IBDA_SignalStatistics (or live TS state).
    bool readStats(WinBdaStats& out) const;

    // Reads raw MPEG-2 TS bytes captured by the custom COM TS sink filter.
    size_t readTs(uint8_t* dst, size_t maxBytes, int timeoutMs);

    // Returns true if the BDA graph is currently open and running.
    bool isOpen() const;

    // Returns the last diagnostic message.
    std::string lastError() const;

    // Stops and tears down the DirectShow BDA graph and releases all COM objects.
    void close();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace nesdr

#endif  // _WIN32
