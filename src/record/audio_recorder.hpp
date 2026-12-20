#pragma once

#include "audio/wav.hpp"

#include <filesystem>
#include <mutex>
#include <string>

namespace nesdr {

class AudioRecorder {
public:
    bool start(const std::filesystem::path& dir, int sampleRate = 48000);
    bool startNamed(const std::filesystem::path& path, int sampleRate = 48000);
    void stop();
    bool recording() const { return writer_.isOpen(); }
    void setSquelchTriggered(bool on) { squelchTriggered_ = on; }
    bool squelchTriggered() const { return squelchTriggered_; }
    void push(const float* samples, size_t n, bool squelchOpen);
    double durationSec() const { return writer_.durationSec(); }
    uint64_t bytesWritten() const { return writer_.bytesWritten(); }
    std::filesystem::path path() const { return writer_.path(); }

private:
    WavWriter writer_;
    bool squelchTriggered_ = false;
    mutable std::mutex mu_;
};

}  // namespace nesdr
