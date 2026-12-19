#include "audio/audio_engine.hpp"

#include "miniaudio.h"

#include <cstring>

namespace nesdr {

AudioEngine::AudioEngine() {
    auto* ctx = new ma_context();
    if (ma_context_init(nullptr, 0, nullptr, ctx) == MA_SUCCESS) {
        context_ = ctx;
    } else {
        delete ctx;
        lastError_ = "Failed to initialise audio context";
    }
}

AudioEngine::~AudioEngine() {
    stop();
    if (context_) {
        ma_context_uninit(static_cast<ma_context*>(context_));
        delete static_cast<ma_context*>(context_);
        context_ = nullptr;
    }
}

std::vector<AudioDeviceInfo> AudioEngine::listPlaybackDevices() {
    std::vector<AudioDeviceInfo> out;
    if (!context_) {
        return out;
    }
    ma_device_info* playback = nullptr;
    ma_uint32 count = 0;
    if (ma_context_get_devices(static_cast<ma_context*>(context_), &playback, &count, nullptr, nullptr) !=
        MA_SUCCESS) {
        return out;
    }
    for (ma_uint32 i = 0; i < count; ++i) {
        AudioDeviceInfo d;
        d.index = static_cast<int>(i);
        d.name = playback[i].name;
        d.isDefault = playback[i].isDefault;
        out.push_back(std::move(d));
    }
    return out;
}

void AudioEngine::dataCallback(ma_device* device, void* output, const void*, unsigned int frameCount) {
    auto* self = static_cast<AudioEngine*>(device->pUserData);
    auto* out = static_cast<float*>(output);
    std::vector<float> mono(frameCount, 0.0f);
    if (self && self->pull_) {
        self->pull_(mono.data(), frameCount);
    }
    for (unsigned int i = 0; i < frameCount; ++i) {
        out[2 * i] = mono[i];
        out[2 * i + 1] = mono[i];
    }
}

bool AudioEngine::start(int deviceIndex, PullFn pull) {
    stop();
    pull_ = std::move(pull);
    if (!context_) {
        lastError_ = "Audio context unavailable";
        return false;
    }

    ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
    cfg.playback.format = ma_format_f32;
    cfg.playback.channels = 2;
    cfg.sampleRate = 48000;
    cfg.dataCallback = &AudioEngine::dataCallback;
    cfg.pUserData = this;

    ma_device_info* playback = nullptr;
    ma_uint32 count = 0;
    ma_context_get_devices(static_cast<ma_context*>(context_), &playback, &count, nullptr, nullptr);
    if (deviceIndex >= 0 && static_cast<ma_uint32>(deviceIndex) < count) {
        cfg.playback.pDeviceID = &playback[deviceIndex].id;
    }

    auto* dev = new ma_device();
    if (ma_device_init(static_cast<ma_context*>(context_), &cfg, dev) != MA_SUCCESS) {
        delete dev;
        lastError_ = "Failed to open audio output device";
        return false;
    }
    if (ma_device_start(dev) != MA_SUCCESS) {
        ma_device_uninit(dev);
        delete dev;
        lastError_ = "Failed to start audio output device";
        return false;
    }
    device_ = dev;
    deviceIndex_ = deviceIndex;
    running_ = true;
    lastError_.clear();
    return true;
}

void AudioEngine::stop() {
    if (device_) {
        auto* dev = static_cast<ma_device*>(device_);
        ma_device_uninit(dev);
        delete dev;
        device_ = nullptr;
    }
    running_ = false;
}

}  // namespace nesdr
