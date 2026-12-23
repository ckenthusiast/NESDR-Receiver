#include "tv/driver_manager.hpp"

#include "tv/dvb_paths.hpp"

#if defined(_WIN32) || defined(__linux__)
#include "tv/rtl2832u_usb_dvbt.hpp"
#endif
#ifdef _WIN32
#include "tv/win_bda_tuner.hpp"
#endif

#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#ifdef __linux__
#include <dlfcn.h>
#endif

namespace nesdr {
namespace {

#ifdef __linux__
constexpr int kLibusbNotFound = -5;
constexpr int kLibusbNotSupported = -12;

struct UsbApi {
    void* handle = nullptr;
    int (*init)(void** ctx) = nullptr;
    void (*exit)(void* ctx) = nullptr;
    long (*get_device_list)(void* ctx, void*** list) = nullptr;
    void (*free_device_list)(void** list, int unref) = nullptr;
    int (*get_device_descriptor)(void* dev, void* desc) = nullptr;
    int (*open)(void* dev, void** handle) = nullptr;
    void (*close)(void* handle) = nullptr;
    int (*kernel_driver_active)(void* handle, int iface) = nullptr;
    int (*detach_kernel_driver)(void* handle, int iface) = nullptr;
    int (*attach_kernel_driver)(void* handle, int iface) = nullptr;
    const char* (*strerror)(int err) = nullptr;
};

template <typename T>
T sym(void* handle, const char* name) {
    return reinterpret_cast<T>(dlsym(handle, name));
}

UsbApi& usbApi() {
    static UsbApi api;
    static bool tried = false;
    if (tried) return api;
    tried = true;
    api.handle = dlopen("libusb-1.0.so.0", RTLD_NOW);
    if (!api.handle) api.handle = dlopen("libusb-1.0.so", RTLD_NOW);
    if (!api.handle) return api;
    api.init = sym<int (*)(void**)>(api.handle, "libusb_init");
    api.exit = sym<void (*)(void*)>(api.handle, "libusb_exit");
    api.get_device_list = sym<long (*)(void*, void***)>(api.handle, "libusb_get_device_list");
    api.free_device_list = sym<void (*)(void**, int)>(api.handle, "libusb_free_device_list");
    api.get_device_descriptor = sym<int (*)(void*, void*)>(api.handle, "libusb_get_device_descriptor");
    api.open = sym<int (*)(void*, void**)>(api.handle, "libusb_open");
    api.close = sym<void (*)(void*)>(api.handle, "libusb_close");
    api.kernel_driver_active = sym<int (*)(void*, int)>(api.handle, "libusb_kernel_driver_active");
    api.detach_kernel_driver = sym<int (*)(void*, int)>(api.handle, "libusb_detach_kernel_driver");
    api.attach_kernel_driver = sym<int (*)(void*, int)>(api.handle, "libusb_attach_kernel_driver");
    api.strerror = sym<const char* (*)(int)>(api.handle, "libusb_strerror");
    if (!api.init || !api.exit || !api.get_device_list || !api.free_device_list || !api.get_device_descriptor ||
        !api.open || !api.close || !api.kernel_driver_active || !api.detach_kernel_driver ||
        !api.attach_kernel_driver) {
        dlclose(api.handle);
        api = {};
    }
    return api;
}

bool usbReady() { return usbApi().handle != nullptr; }

std::string usbError(int rc) {
    auto& api = usbApi();
    if (api.strerror) {
        const char* text = api.strerror(rc);
        if (text && *text) return text;
    }
    return "libusb error " + std::to_string(rc);
}

struct FoundDongle {
    void* device = nullptr;
    uint16_t vendor = 0;
    uint16_t product = 0;
};

// Opens a short-lived libusb session, finds the preferred RTL2832 dongle, and
// runs `fn` with an open handle. The handle and session are always closed.
template <typename Fn>
bool withDongle(std::string& error, Fn&& fn) {
    auto& api = usbApi();
    if (!usbReady()) {
        error = "libusb-1.0 is not available";
        return false;
    }
    void* ctx = nullptr;
    if (api.init(&ctx) != 0 || !ctx) {
        error = "Could not start libusb";
        return false;
    }
    void** list = nullptr;
    const long count = api.get_device_list(ctx, &list);
    FoundDongle chosen;
    int bestRank = 1000;
    if (count > 0 && list) {
        for (long i = 0; i < count; ++i) {
            unsigned char desc[18]{};
            if (api.get_device_descriptor(list[i], desc) != 0) continue;
            const uint16_t vendor = static_cast<uint16_t>(desc[8] | (desc[9] << 8));
            const uint16_t product = static_cast<uint16_t>(desc[10] | (desc[11] << 8));
            if (!isRtl2832UsbId(vendor, product)) continue;
            int rank = 2;
            if (vendor == 0x0bda && product == 0x2838) rank = 0;
            else if (vendor == 0x0bda && product == 0x2832) rank = 1;
            if (rank < bestRank) {
                bestRank = rank;
                chosen.device = list[i];
                chosen.vendor = vendor;
                chosen.product = product;
            }
        }
    }
    bool ok = false;
    if (!chosen.device) {
        error = "No NESDR dongle connected";
    } else {
        void* handle = nullptr;
        const int opened = api.open(chosen.device, &handle);
        if (opened != 0 || !handle) {
            error = "Could not open the NESDR USB device: " + usbError(opened);
        } else {
            ok = fn(api, handle, error);
            api.close(handle);
        }
    }
    if (list) api.free_device_list(list, 1);
    api.exit(ctx);
    return ok;
}

bool moduleIsLoaded() {
    std::error_code ec;
    return std::filesystem::exists("/sys/module/dvb_usb_rtl28xxu", ec);
}

bool waitForFrontend(bool wantPresent, int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (dvbtFrontendPresent() == wantPresent) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return dvbtFrontendPresent() == wantPresent;
}

bool ignoreIfaceError(int rc) {
    return rc == 0 || rc == kLibusbNotFound || rc == kLibusbNotSupported;
}
#endif

}  // namespace

const std::vector<std::pair<uint16_t, uint16_t>>& rtl2832UsbIds() {
    static const std::vector<std::pair<uint16_t, uint16_t>> kIds = {
        {0x0bda, 0x2838}, {0x0bda, 0x2832}, {0x0413, 0x6680}, {0x0413, 0x6f0f}, {0x0458, 0x707f},
        {0x0ccd, 0x00a9}, {0x0ccd, 0x00b3}, {0x0ccd, 0x00b4}, {0x0ccd, 0x00b5}, {0x0ccd, 0x00b7},
        {0x0ccd, 0x00b8}, {0x0ccd, 0x00b9}, {0x0ccd, 0x00c0}, {0x0ccd, 0x00c6}, {0x0ccd, 0x00d3},
        {0x0ccd, 0x00d7}, {0x0ccd, 0x00e0}, {0x1554, 0x5020}, {0x15f4, 0x0131}, {0x15f4, 0x0133},
        {0x185b, 0x0620}, {0x185b, 0x0650}, {0x185b, 0x0680}, {0x1b80, 0xd393}, {0x1b80, 0xd394},
        {0x1b80, 0xd395}, {0x1b80, 0xd397}, {0x1b80, 0xd398}, {0x1b80, 0xd39d}, {0x1b80, 0xd3a4},
        {0x1b80, 0xd3a8}, {0x1b80, 0xd3af}, {0x1b80, 0xd3b0}, {0x1d19, 0x1101}, {0x1d19, 0x1102},
        {0x1d19, 0x1103}, {0x1d19, 0x1104}, {0x1f4d, 0xa803}, {0x1f4d, 0xb803}, {0x1f4d, 0xc803},
        {0x1f4d, 0xd286}, {0x1f4d, 0xd803},
    };
    return kIds;
}

bool isRtl2832UsbId(uint16_t vendor, uint16_t product) {
    for (const auto& id : rtl2832UsbIds()) {
        if (id.first == vendor && id.second == product) return true;
    }
    return false;
}

DriverManager::DriverManager() {
#ifdef __linux__
    libusbReady_ = usbReady();
#endif
    refresh();
}

DriverManager::~DriverManager() {
    if (worker_.joinable()) worker_.join();
}

void DriverManager::refresh() {
#ifdef __linux__
    moduleLoaded_ = moduleIsLoaded();
    const bool usbDvbtReady = rtl2832uUsbDevicePresent();
    const bool kernelFePresent = !findDvbtAdapterDir().empty();
    frontendPresent_ = usbDvbtReady || kernelFePresent;
    libusbReady_ = usbDvbtReady || usbReady();
    const auto now = std::chrono::steady_clock::now();
    if (kernelFePresent) {
        kernelActive_ = true;
    } else if (lastKernelProbe_.time_since_epoch().count() == 0 ||
               now - lastKernelProbe_ > std::chrono::milliseconds(400)) {
        lastKernelProbe_ = now;
        kernelActive_ = kernelDriverActive();
    }
    if (!switching_.load()) {
        if (usbDvbtReady && !kernelActive_) {
            dvbtMode_ = false;
            setStatus("libusb ready (unified SDR + DVB-T)");
        } else if (kernelFePresent) {
            dvbtMode_ = true;
            setStatus("DVB-T driver ready  ·  " + (findDvbtAdapterDir() / "frontend0").string());
        } else if (dvbtMode_) {
            setStatus("DVB-T frontend is not present");
        } else {
            setStatus("SDR driver  ·  librtlsdr");
        }
    }
#elif defined(_WIN32)
    const bool usbReady = rtl2832uUsbDevicePresent();
    const bool bdaReady = !usbReady && winBdaTunerPresent();
    frontendPresent_ = usbReady || bdaReady;
    moduleLoaded_ = frontendPresent_;
    libusbReady_ = usbReady;
    kernelActive_ = bdaReady;
    if (!switching_.load()) {
        if (usbReady) {
            dvbtMode_ = false;
            setStatus("WinUSB ready (unified SDR + DVB-T)");
        } else if (bdaReady) {
            dvbtMode_ = true;
            const std::string name = winBdaPreferredTunerName();
            setStatus(name.empty() ? "Windows DVB-T BDA fallback" : ("Windows DVB-T BDA fallback  ·  " + name));
        } else {
            dvbtMode_ = false;
            if (winRtlUsbDevicePresent()) {
                setStatus("NESDR detected — launch Zadig to install WinUSB (SDR + DVB-T)");
            } else {
                setStatus("No NESDR dongle connected");
            }
        }
    }
#else
    moduleLoaded_ = false;
    frontendPresent_ = false;
    libusbReady_ = false;
    setStatus("DVB-T driver switching is unavailable on this platform");
#endif
}

bool DriverManager::donglePresent() const {
#ifdef __linux__
    std::string error;
    bool found = false;
    withDongle(error, [&](UsbApi&, void*, std::string&) {
        found = true;
        return true;
    });
    return found;
#elif defined(_WIN32)
    return winRtlUsbDevicePresent();
#else
    return false;
#endif
}

bool DriverManager::kernelDriverActive() const {
#ifdef __linux__
    std::string error;
    bool active = false;
    withDongle(error, [&](UsbApi& api, void* handle, std::string&) {
        active = api.kernel_driver_active(handle, 0) == 1 || api.kernel_driver_active(handle, 1) == 1;
        return true;
    });
    return active;
#else
    return false;
#endif
}

bool DriverManager::dvbHoldsDongle() const {
#ifdef __linux__
    return kernelActive_ || !findDvbtAdapterDir().empty();
#else
    return kernelActive_;
#endif
}

std::string DriverManager::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    return status_;
}

void DriverManager::setStatus(const std::string& text) {
    std::lock_guard<std::mutex> lock(mu_);
    status_ = text;
}

void DriverManager::switchToSdr() {
    if (switching_.load()) return;
    if (worker_.joinable()) worker_.join();
    switching_ = true;
    setStatus("Switching to SDR…");
    worker_ = std::thread([this] { runSwitch(false); });
}

void DriverManager::switchToDvb() {
    if (switching_.load()) return;
    if (worker_.joinable()) worker_.join();
    switching_ = true;
    setStatus("Switching to DVB-T…");
    worker_ = std::thread([this] { runSwitch(true); });
}

bool DriverManager::waitUntilIdle(int timeoutMs) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (switching_.load() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (worker_.joinable() && !switching_.load()) worker_.join();
    return !switching_.load();
}

void DriverManager::runSwitch(bool toDvbt) {
#ifdef __linux__
    refresh();
    if (toDvbt && frontendPresent_) {
        dvbtMode_ = true;
        setStatus("DVB-T driver ready  ·  " + dvbtFrontendPath());
        switching_ = false;
        return;
    }
    if (!toDvbt && !frontendPresent_ && !kernelDriverActive()) {
        dvbtMode_ = false;
        setStatus("SDR driver  ·  librtlsdr");
        switching_ = false;
        return;
    }

    std::string error;
    const bool handed = withDongle(error, [&](UsbApi& api, void* handle, std::string& err) {
        if (!toDvbt) {
            if (api.kernel_driver_active(handle, 0) == 1) {
                const int rc = api.detach_kernel_driver(handle, 0);
                if (rc != 0) {
                    err = "Could not detach the DVB-T kernel driver: " + usbError(rc);
                    return false;
                }
            }
            if (api.kernel_driver_active(handle, 1) == 1) {
                const int rc = api.detach_kernel_driver(handle, 1);
                if (!ignoreIfaceError(rc)) {
                    err = "Could not detach the DVB-T kernel driver: " + usbError(rc);
                    return false;
                }
            }
            return true;
        }
        if (api.kernel_driver_active(handle, 0) == 0) {
            const int rc = api.attach_kernel_driver(handle, 0);
            if (rc != 0) {
                err = "Could not attach the DVB-T kernel driver: " + usbError(rc);
                return false;
            }
        }
        if (api.kernel_driver_active(handle, 1) == 0) {
            const int rc = api.attach_kernel_driver(handle, 1);
            if (!ignoreIfaceError(rc)) {
                err = "Could not attach the DVB-T kernel driver: " + usbError(rc);
                return false;
            }
        }
        return true;
    });

    if (!handed) {
        refresh();
        if (!toDvbt && !dvbtFrontendPresent()) {
            dvbtMode_ = false;
            setStatus("SDR driver  ·  librtlsdr");
        } else {
            setStatus(error.empty() ? "Could not switch the NESDR driver" : error);
        }
        switching_ = false;
        return;
    }

    if (toDvbt) {
        const bool ready = waitForFrontend(true, 2500);
        refresh();
        if (ready) {
            dvbtMode_ = true;
            setStatus("DVB-T driver ready  ·  " + dvbtFrontendPath());
        } else if (!moduleIsLoaded()) {
            dvbtMode_ = false;
            setStatus("dvb_usb_rtl28xxu kernel module is not loaded");
        } else {
            dvbtMode_ = false;
            setStatus("DVB-T frontend did not appear");
        }
    } else {
        waitForFrontend(false, 1500);
        refresh();
        dvbtMode_ = false;
        if (!frontendPresent_) setStatus("SDR driver  ·  librtlsdr");
        else setStatus("DVB-T driver is still holding the dongle");
    }
#elif defined(_WIN32)
    std::string msg;
    if (toDvbt && rtl2832uUsbDevicePresent(true)) {
        setStatus("WinUSB ready (unified SDR + DVB-T)");
    } else if (toDvbt && !winRtlUsbDevicePresent(true) && !winBdaTunerPresent(true)) {
        setStatus("No NESDR dongle connected — plug in NESDR SMArt v5 and install WinUSB (Zadig)");
    } else if (winLaunchDriverHelper("drivers\\zadig.exe", false, msg)) {
        setStatus("Opened Zadig — select Bulk-In Interface 0 (0BDA:2838) and install WinUSB (SDR + DVB-T)");
    } else {
        setStatus(msg + " — run Zadig to install WinUSB for both SDR and DVB-T");
    }
    rtl2832uUsbDevicePresent(true);
    winBdaTunerPresent(true);
    winRtlUsbDevicePresent(true);
#else
    (void)toDvbt;
    setStatus("Driver switching is unavailable on this platform");
#endif
    switching_ = false;
}

}  // namespace nesdr
