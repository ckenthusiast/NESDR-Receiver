#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

struct ma_device;

namespace nesdr {

struct AudioDeviceInfo {
    int index = -1;
    std::string name;
    bool isDefault = false;
};

class AudioEngine {
public:
    using PullFn = std::function<size_t(float*, size_t)>;

    AudioEngine();
    ~AudioEngine();

    std::vector<AudioDeviceInfo> listPlaybackDevices();
    bool start(int deviceIndex, PullFn pull);
    void stop();
    bool running() const { return running_; }
    int currentDevice() const { return deviceIndex_; }
    std::string lastError() const { return lastError_; }

private:
    static void dataCallback(ma_device* device, void* output, const void* input, unsigned int frameCount);

    ma_device* device_ = nullptr;
    void* context_ = nullptr;
    PullFn pull_;
    std::atomic<bool> running_{false};
    int deviceIndex_ = -1;
    std::string lastError_;
};

}  // namespace nesdr
