#pragma once

#include "sdr/sdr_source.hpp"
#include "util/types.hpp"

#include <memory>
#include <vector>

namespace nesdr {

class DeviceManager {
public:
    std::vector<DeviceInfo> listRtlDevices() const;
    int rtlDeviceCount() const;
    bool rtlAvailable() const;
    std::string rtlStatus() const;
};

const std::vector<double>& supportedSampleRates();

}  // namespace nesdr
