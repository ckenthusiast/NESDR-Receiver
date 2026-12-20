#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace nesdr {

// RTL2832U USB IDs. 0bda:2838 is preferred when several dongles are present.
const std::vector<std::pair<uint16_t, uint16_t>>& rtl2832UsbIds();
bool isRtl2832UsbId(uint16_t vendor, uint16_t product);

// In-process handoff between librtlsdr and dvb_usb_rtl28xxu.
// Linux uses libusb kernel-driver detach/attach. No pkexec, sudo, or modprobe.
class DriverManager {
public:
    DriverManager();
    ~DriverManager();

    DriverManager(const DriverManager&) = delete;
    DriverManager& operator=(const DriverManager&) = delete;

    void refresh();
    bool moduleLoaded() const { return moduleLoaded_; }
    bool frontendPresent() const { return frontendPresent_; }
    bool switching() const { return switching_.load(); }
    bool dvbtMode() const { return dvbtMode_; }
    bool libusbReady() const { return libusbReady_; }
    bool donglePresent() const;
    bool kernelDriverActive() const;
    // True when the DVB kernel driver currently owns the dongle.
    bool dvbHoldsDongle() const;
    std::string status() const;

    // Caller must close DVB-T file descriptors before switchToSdr(), and must
    // close librtlsdr / DAB / analogue capture before switchToDvb().
    void switchToSdr();
    void switchToDvb();
    bool waitUntilIdle(int timeoutMs);

private:
    void runSwitch(bool toDvbt);
    void setStatus(const std::string& text);

    mutable std::mutex mu_;
    std::thread worker_;
    std::atomic<bool> switching_{false};
    bool moduleLoaded_ = false;
    bool frontendPresent_ = false;
    bool dvbtMode_ = false;
    bool libusbReady_ = false;
    bool kernelActive_ = false;
    std::chrono::steady_clock::time_point lastKernelProbe_{};
    std::string status_ = "SDR driver";
};

}  // namespace nesdr
