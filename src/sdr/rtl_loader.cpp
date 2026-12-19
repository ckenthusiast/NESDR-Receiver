#include "sdr/rtl_loader.hpp"

#include <cstring>
#include <type_traits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#if NESDR_HAS_RTLSDR
#include <rtl-sdr.h>
#endif

namespace nesdr {

const std::vector<int>& r820tGainTenths() {
    static const std::vector<int> kGains = {
        0,   9,   14,  27,  37,  77,  87,  125, 144, 157, 166, 197, 207, 229,
        254, 280, 297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496};
    return kGains;
}

RtlLoader& RtlLoader::instance() {
    static RtlLoader loader;
    return loader;
}

RtlLoader::RtlLoader() {
    load();
}

RtlLoader::~RtlLoader() {
#ifdef _WIN32
    if (handle_) {
        FreeLibrary(static_cast<HMODULE>(handle_));
    }
#else
    if (handle_) {
        dlclose(handle_);
    }
#endif
}

#if !NESDR_HAS_RTLSDR
static void* lookup(void* handle, const char* name) {
#ifdef _WIN32
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle), name));
#else
    return dlsym(handle, name);
#endif
}
#endif

bool RtlLoader::load() {
#if NESDR_HAS_RTLSDR
    api_.get_device_count = []() { return rtlsdr_get_device_count(); };
    api_.get_device_name = [](uint32_t i) { return rtlsdr_get_device_name(i); };
    api_.get_device_usb_strings = [](uint32_t i, char* m, char* p, char* s) {
        return rtlsdr_get_device_usb_strings(i, m, p, s);
    };
    api_.open = [](RtlSdrApi::rtlsdr_dev_t** d, uint32_t i) {
        return rtlsdr_open(reinterpret_cast<rtlsdr_dev_t**>(d), i);
    };
    api_.close = [](RtlSdrApi::rtlsdr_dev_t* d) { return rtlsdr_close(reinterpret_cast<rtlsdr_dev_t*>(d)); };
    api_.set_center_freq = [](RtlSdrApi::rtlsdr_dev_t* d, uint32_t f) {
        return rtlsdr_set_center_freq(reinterpret_cast<rtlsdr_dev_t*>(d), f);
    };
    api_.get_center_freq = [](RtlSdrApi::rtlsdr_dev_t* d) {
        return rtlsdr_get_center_freq(reinterpret_cast<rtlsdr_dev_t*>(d));
    };
    api_.set_sample_rate = [](RtlSdrApi::rtlsdr_dev_t* d, uint32_t r) {
        return rtlsdr_set_sample_rate(reinterpret_cast<rtlsdr_dev_t*>(d), r);
    };
    api_.get_sample_rate = [](RtlSdrApi::rtlsdr_dev_t* d) {
        return rtlsdr_get_sample_rate(reinterpret_cast<rtlsdr_dev_t*>(d));
    };
    api_.set_tuner_gain_mode = [](RtlSdrApi::rtlsdr_dev_t* d, int m) {
        return rtlsdr_set_tuner_gain_mode(reinterpret_cast<rtlsdr_dev_t*>(d), m);
    };
    api_.set_tuner_gain = [](RtlSdrApi::rtlsdr_dev_t* d, int g) {
        return rtlsdr_set_tuner_gain(reinterpret_cast<rtlsdr_dev_t*>(d), g);
    };
    api_.get_tuner_gain = [](RtlSdrApi::rtlsdr_dev_t* d) {
        return rtlsdr_get_tuner_gain(reinterpret_cast<rtlsdr_dev_t*>(d));
    };
    api_.get_tuner_gains = [](RtlSdrApi::rtlsdr_dev_t* d, int* g) {
        return rtlsdr_get_tuner_gains(reinterpret_cast<rtlsdr_dev_t*>(d), g);
    };
    api_.set_agc_mode = [](RtlSdrApi::rtlsdr_dev_t* d, int on) {
        return rtlsdr_set_agc_mode(reinterpret_cast<rtlsdr_dev_t*>(d), on);
    };
    api_.set_freq_correction = [](RtlSdrApi::rtlsdr_dev_t* d, int ppm) {
        return rtlsdr_set_freq_correction(reinterpret_cast<rtlsdr_dev_t*>(d), ppm);
    };
    api_.get_freq_correction = [](RtlSdrApi::rtlsdr_dev_t* d) {
        return rtlsdr_get_freq_correction(reinterpret_cast<rtlsdr_dev_t*>(d));
    };
    api_.set_direct_sampling = [](RtlSdrApi::rtlsdr_dev_t* d, int m) {
        return rtlsdr_set_direct_sampling(reinterpret_cast<rtlsdr_dev_t*>(d), m);
    };
    api_.get_direct_sampling = [](RtlSdrApi::rtlsdr_dev_t* d) {
        return rtlsdr_get_direct_sampling(reinterpret_cast<rtlsdr_dev_t*>(d));
    };
    api_.set_offset_tuning = [](RtlSdrApi::rtlsdr_dev_t* d, int on) {
        return rtlsdr_set_offset_tuning(reinterpret_cast<rtlsdr_dev_t*>(d), on);
    };
    api_.get_offset_tuning = [](RtlSdrApi::rtlsdr_dev_t* d) {
        return rtlsdr_get_offset_tuning(reinterpret_cast<rtlsdr_dev_t*>(d));
    };
    api_.reset_buffer = [](RtlSdrApi::rtlsdr_dev_t* d) {
        return rtlsdr_reset_buffer(reinterpret_cast<rtlsdr_dev_t*>(d));
    };
    api_.read_sync = [](RtlSdrApi::rtlsdr_dev_t* d, void* buf, int len, int* n) {
        return rtlsdr_read_sync(reinterpret_cast<rtlsdr_dev_t*>(d), buf, len, n);
    };
    available_ = true;
    return true;
#else
#ifdef _WIN32
    const char* names[] = {"rtlsdr.dll", "librtlsdr.dll"};
    for (const char* name : names) {
        handle_ = LoadLibraryA(name);
        if (handle_) {
            break;
        }
    }
#else
    const char* names[] = {"librtlsdr.so.0", "librtlsdr.so.2", "librtlsdr.so"};
    for (const char* name : names) {
        handle_ = dlopen(name, RTLD_NOW);
        if (handle_) {
            break;
        }
    }
#endif
    if (!handle_) {
        error_ = "librtlsdr not found";
        available_ = false;
        return false;
    }

    auto bind = [&](auto& fn, const char* name) {
        fn = reinterpret_cast<std::decay_t<decltype(fn)>>(lookup(handle_, name));
        return fn != nullptr;
    };

    bool ok = true;
    ok &= bind(api_.get_device_count, "rtlsdr_get_device_count");
    ok &= bind(api_.get_device_name, "rtlsdr_get_device_name");
    ok &= bind(api_.get_device_usb_strings, "rtlsdr_get_device_usb_strings");
    ok &= bind(api_.open, "rtlsdr_open");
    ok &= bind(api_.close, "rtlsdr_close");
    ok &= bind(api_.set_center_freq, "rtlsdr_set_center_freq");
    ok &= bind(api_.get_center_freq, "rtlsdr_get_center_freq");
    ok &= bind(api_.set_sample_rate, "rtlsdr_set_sample_rate");
    ok &= bind(api_.get_sample_rate, "rtlsdr_get_sample_rate");
    ok &= bind(api_.set_tuner_gain_mode, "rtlsdr_set_tuner_gain_mode");
    ok &= bind(api_.set_tuner_gain, "rtlsdr_set_tuner_gain");
    ok &= bind(api_.get_tuner_gain, "rtlsdr_get_tuner_gain");
    ok &= bind(api_.get_tuner_gains, "rtlsdr_get_tuner_gains");
    ok &= bind(api_.set_agc_mode, "rtlsdr_set_agc_mode");
    ok &= bind(api_.set_freq_correction, "rtlsdr_set_freq_correction");
    ok &= bind(api_.get_freq_correction, "rtlsdr_get_freq_correction");
    ok &= bind(api_.set_direct_sampling, "rtlsdr_set_direct_sampling");
    ok &= bind(api_.get_direct_sampling, "rtlsdr_get_direct_sampling");
    ok &= bind(api_.set_offset_tuning, "rtlsdr_set_offset_tuning");
    ok &= bind(api_.get_offset_tuning, "rtlsdr_get_offset_tuning");
    ok &= bind(api_.reset_buffer, "rtlsdr_reset_buffer");
    ok &= bind(api_.read_sync, "rtlsdr_read_sync");
    available_ = ok;
    if (!ok) {
        error_ = "librtlsdr is missing required symbols";
    }
    return ok;
#endif
}

std::vector<DeviceInfo> RtlLoader::enumerate() const {
    std::vector<DeviceInfo> out;
    if (!available_ || !api_.get_device_count) {
        return out;
    }
    const int count = static_cast<int>(api_.get_device_count());
    for (int i = 0; i < count; ++i) {
        DeviceInfo d;
        d.index = i;
        d.name = api_.get_device_name ? api_.get_device_name(static_cast<uint32_t>(i)) : "RTL-SDR";
        char manufact[256] = {};
        char product[256] = {};
        char serial[256] = {};
        if (api_.get_device_usb_strings) {
            api_.get_device_usb_strings(static_cast<uint32_t>(i), manufact, product, serial);
        }
        d.manufacturer = manufact;
        d.product = product;
        d.serial = serial;
        if (!d.product.empty()) {
            d.name = d.product;
        }
        out.push_back(std::move(d));
    }
    return out;
}

}  // namespace nesdr
