#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace nesdr {

// Switches the NESDR between the DVB kernel driver and librtlsdr.
// Automatic switches use the passwordless helper only. pkexec runs only when
// the user explicitly asks, and then as a single prompt.
// Windows reports the WinUSB / BDA driver split and does not switch.
class DriverSwitcher {
public:
    DriverSwitcher();
    ~DriverSwitcher();

    DriverSwitcher(const DriverSwitcher&) = delete;
    DriverSwitcher& operator=(const DriverSwitcher&) = delete;

    void refresh();
    void refreshHelper();
    bool moduleLoaded() const { return moduleLoaded_; }
    bool frontendPresent() const { return frontendPresent_; }
    bool switching() const { return switching_.load(); }
    bool dvbtMode() const { return dvbtMode_; }
    bool switchedByUs() const { return switchedByUs_; }
    bool passwordlessHelperReady() const { return helperReady_; }
    std::string status() const;

    // Starts a background switch. The caller must already have released the
    // RTL-SDR USB handle before switchToDvbt(). allowPrompt is false for tab
    // switches, startup, and exit; true only after an explicit button click.
    void switchToDvbt(bool allowPrompt = false);
    void switchToSdr(bool allowPrompt = false);
    bool waitUntilIdle(int timeoutMs);

private:
    void runSwitch(bool toDvbt, bool allowPrompt);
    void setStatus(const std::string& text);

    mutable std::mutex mu_;
    std::thread worker_;
    std::atomic<bool> switching_{false};
    bool moduleLoaded_ = false;
    bool frontendPresent_ = false;
    bool dvbtMode_ = false;
    bool switchedByUs_ = false;
    bool helperReady_ = false;
    std::string status_ = "SDR driver";
};

}  // namespace nesdr
