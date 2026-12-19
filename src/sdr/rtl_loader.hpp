#pragma once

#include "util/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace nesdr {

struct RtlSdrApi {
    using rtlsdr_dev_t = void;

    uint32_t (*get_device_count)() = nullptr;
    const char* (*get_device_name)(uint32_t) = nullptr;
    int (*get_device_usb_strings)(uint32_t, char*, char*, char*) = nullptr;
    int (*open)(rtlsdr_dev_t**, uint32_t) = nullptr;
    int (*close)(rtlsdr_dev_t*) = nullptr;
    int (*set_center_freq)(rtlsdr_dev_t*, uint32_t) = nullptr;
    uint32_t (*get_center_freq)(rtlsdr_dev_t*) = nullptr;
    int (*set_sample_rate)(rtlsdr_dev_t*, uint32_t) = nullptr;
    uint32_t (*get_sample_rate)(rtlsdr_dev_t*) = nullptr;
    int (*set_tuner_gain_mode)(rtlsdr_dev_t*, int) = nullptr;
    int (*set_tuner_gain)(rtlsdr_dev_t*, int) = nullptr;
    int (*get_tuner_gain)(rtlsdr_dev_t*) = nullptr;
    int (*get_tuner_gains)(rtlsdr_dev_t*, int*) = nullptr;
    int (*set_agc_mode)(rtlsdr_dev_t*, int) = nullptr;
    int (*set_freq_correction)(rtlsdr_dev_t*, int) = nullptr;
    int (*get_freq_correction)(rtlsdr_dev_t*) = nullptr;
    int (*set_direct_sampling)(rtlsdr_dev_t*, int) = nullptr;
    int (*get_direct_sampling)(rtlsdr_dev_t*) = nullptr;
    int (*set_offset_tuning)(rtlsdr_dev_t*, int) = nullptr;
    int (*get_offset_tuning)(rtlsdr_dev_t*) = nullptr;
    int (*reset_buffer)(rtlsdr_dev_t*) = nullptr;
    int (*read_sync)(rtlsdr_dev_t*, void*, int, int*) = nullptr;
};

class RtlLoader {
public:
    static RtlLoader& instance();

    bool available() const { return available_; }
    const std::string& error() const { return error_; }
    const RtlSdrApi& api() const { return api_; }
    std::vector<DeviceInfo> enumerate() const;

private:
    RtlLoader();
    ~RtlLoader();
    RtlLoader(const RtlLoader&) = delete;
    RtlLoader& operator=(const RtlLoader&) = delete;

    bool load();
    void* handle_ = nullptr;
    bool available_ = false;
    std::string error_;
    RtlSdrApi api_{};
};

// Discrete R820T2 / R860 gain steps in tenths of a dB, used when the device
// cannot be queried.
const std::vector<int>& r820tGainTenths();

}  // namespace nesdr
