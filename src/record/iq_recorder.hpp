#pragma once

#include "audio/wav.hpp"
#include "util/types.hpp"

#include <filesystem>
#include <mutex>
#include <vector>

namespace nesdr {

class IqRecorder {
public:
    bool start(const std::filesystem::path& dir, IqFormat format, double centerHz, double sampleRate);
    bool startNamed(const std::filesystem::path& path, IqFormat format, double centerHz, double sampleRate);
    void stop();
    bool recording() const { return recording_; }
    void push(const Complex* iq, size_t n);
    double durationSec() const;
    uint64_t bytesWritten() const { return bytes_; }
    std::filesystem::path path() const { return path_; }
    IqFormat format() const { return format_; }

private:
    std::filesystem::path path_;
    IqFormat format_ = IqFormat::CF32;
    double centerHz_ = 0.0;
    double sampleRate_ = 0.0;
    bool recording_ = false;
    uint64_t frames_ = 0;
    uint64_t bytes_ = 0;
    FILE* fp_ = nullptr;
    WavWriter wav_;
    std::mutex mu_;
};

}  // namespace nesdr
