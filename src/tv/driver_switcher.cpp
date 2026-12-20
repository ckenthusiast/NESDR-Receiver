#include "tv/driver_switcher.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#ifdef __linux__
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace nesdr {
namespace {

#ifdef __linux__
bool pathExists(const char* path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}

int runCommand(const std::string& cmd) {
    const int rc = std::system(cmd.c_str());
    if (rc == -1) return -1;
    if (WIFEXITED(rc)) return WEXITSTATUS(rc);
    return -1;
}

bool helperInstalled() {
    return pathExists("/usr/local/sbin/nesdr-driver-switch");
}

int runHelper(const char* mode) {
    return runCommand(std::string("sudo -n /usr/local/sbin/nesdr-driver-switch ") + mode + " >/dev/null 2>&1");
}

int runPkexecModprobe(bool toDvbt) {
    if (toDvbt) {
        return runCommand("pkexec /usr/sbin/modprobe dvb_usb_rtl28xxu >/dev/null 2>&1");
    }
    // One prompt. modprobe -r unloads unused dependent modules with the parent.
    return runCommand("pkexec /usr/sbin/modprobe -r dvb_usb_rtl28xxu >/dev/null 2>&1");
}

bool probePasswordlessHelper() {
    if (!helperInstalled()) return false;
    return runCommand("sudo -n -l /usr/local/sbin/nesdr-driver-switch >/dev/null 2>&1") == 0;
}

bool waitForFrontend(bool wantPresent, int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        const bool present = pathExists("/dev/dvb/adapter0/frontend0");
        if (present == wantPresent) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return pathExists("/dev/dvb/adapter0/frontend0") == wantPresent;
}
#endif

}  // namespace

DriverSwitcher::DriverSwitcher() {
    refreshHelper();
    refresh();
}

void DriverSwitcher::refreshHelper() {
#ifdef __linux__
    helperReady_ = probePasswordlessHelper();
#else
    helperReady_ = false;
#endif
}

DriverSwitcher::~DriverSwitcher() {
    if (worker_.joinable()) worker_.join();
}

void DriverSwitcher::refresh() {
#ifdef __linux__
    moduleLoaded_ = pathExists("/sys/module/dvb_usb_rtl28xxu");
    frontendPresent_ = pathExists("/dev/dvb/adapter0/frontend0");
    if (!switching_.load()) {
        if (frontendPresent_) {
            dvbtMode_ = true;
            setStatus("DVB-T driver ready  ·  /dev/dvb/adapter0");
        } else if (moduleLoaded_) {
            setStatus("dvb_usb_rtl28xxu loaded, waiting for /dev/dvb/adapter0/frontend0");
        } else {
            dvbtMode_ = false;
            setStatus("SDR driver  ·  librtlsdr");
        }
    }
#else
    moduleLoaded_ = false;
    frontendPresent_ = false;
    setStatus("Windows needs WinUSB (Zadig) for SDR and the vendor BDA driver for DVB-T");
#endif
}

std::string DriverSwitcher::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    return status_;
}

void DriverSwitcher::setStatus(const std::string& text) {
    std::lock_guard<std::mutex> lock(mu_);
    status_ = text;
}

void DriverSwitcher::switchToDvbt(bool allowPrompt) {
    if (switching_.load()) return;
    if (worker_.joinable()) worker_.join();
    switching_ = true;
    setStatus("Switching driver to DVB-T…");
    worker_ = std::thread([this, allowPrompt] { runSwitch(true, allowPrompt); });
}

void DriverSwitcher::switchToSdr(bool allowPrompt) {
    if (switching_.load()) return;
    if (worker_.joinable()) worker_.join();
    switching_ = true;
    setStatus("Switching driver to SDR…");
    worker_ = std::thread([this, allowPrompt] { runSwitch(false, allowPrompt); });
}

bool DriverSwitcher::waitUntilIdle(int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (switching_.load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    if (worker_.joinable() && !switching_.load()) worker_.join();
    return !switching_.load();
}

void DriverSwitcher::runSwitch(bool toDvbt, bool allowPrompt) {
#ifdef __linux__
    refresh();
    if (toDvbt && frontendPresent_) {
        dvbtMode_ = true;
        setStatus("DVB-T driver ready  ·  /dev/dvb/adapter0");
        switching_ = false;
        return;
    }
    if (!toDvbt && !moduleLoaded_ && !frontendPresent_) {
        dvbtMode_ = false;
        switchedByUs_ = false;
        setStatus("SDR driver  ·  librtlsdr");
        switching_ = false;
        return;
    }

    int rc = -1;
    if (helperReady_ || helperInstalled()) {
        rc = runHelper(toDvbt ? "dvbt" : "sdr");
    }
    if (rc != 0 && allowPrompt) {
        rc = runPkexecModprobe(toDvbt);
    }
    if (rc != 0 && !allowPrompt) {
        refresh();
        setStatus(toDvbt ? "DVB-T driver needs an explicit switch"
                         : "DVB-T driver is still loaded — switch back to SDR to use Radio/DAB");
        switching_ = false;
        return;
    }

    if (toDvbt) {
        const bool ready = waitForFrontend(true, 5000);
        refresh();
        if (ready) {
            dvbtMode_ = true;
            switchedByUs_ = true;
            setStatus("DVB-T driver ready  ·  /dev/dvb/adapter0");
        } else {
            setStatus(rc == 0 ? "DVB-T frontend did not appear" : "Could not switch to the DVB-T driver");
        }
    } else {
        waitForFrontend(false, 5000);
        // Give udev a moment to bind rtl2832 to librtlsdr again.
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        refresh();
        dvbtMode_ = false;
        switchedByUs_ = false;
        if (!frontendPresent_) setStatus("SDR driver  ·  librtlsdr");
        else setStatus("DVB driver is still holding the dongle");
    }
#else
    (void)toDvbt;
    (void)allowPrompt;
    setStatus("Windows requires switching between WinUSB (Zadig) for SDR and the vendor BDA driver for DVB-T");
#endif
    switching_ = false;
}

}  // namespace nesdr
