#pragma once

#include "util/types.hpp"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace nesdr {

struct WavInfo {
    int sampleRate = 48000;
    int channels = 1;
    int bitsPerSample = 16;
    uint64_t frames = 0;
    double durationSec = 0.0;
};

class WavWriter {
public:
    bool open(const std::filesystem::path& path, int sampleRate, int channels, int bitsPerSample = 16);
    bool writeFloat(const float* samples, size_t count);
    bool writeInt16(const int16_t* samples, size_t count);
    void close();
    bool isOpen() const { return open_; }
    uint64_t framesWritten() const { return frames_; }
    uint64_t bytesWritten() const;
    double durationSec() const;
    const std::filesystem::path& path() const { return path_; }

private:
    void writeHeaderPlaceholder();
    void patchHeader();

    std::filesystem::path path_;
    FILE* fp_ = nullptr;
    bool open_ = false;
    int sampleRate_ = 48000;
    int channels_ = 1;
    int bits_ = 16;
    uint64_t frames_ = 0;
};

class WavReader {
public:
    bool open(const std::filesystem::path& path);
    void close();
    bool isOpen() const { return open_; }
    const WavInfo& info() const { return info_; }
    bool seekFrame(uint64_t frame);
    uint64_t tellFrame() const { return pos_; }
    size_t readFloat(float* out, size_t frames);
    size_t readInterleaved(float* out, size_t frames);
    std::vector<float> readAll();

private:
    std::filesystem::path path_;
    FILE* fp_ = nullptr;
    bool open_ = false;
    WavInfo info_{};
    uint64_t dataOffset_ = 0;
    uint64_t pos_ = 0;
};

bool writeIqWav(const std::filesystem::path& path, const Complex* iq, size_t n, int sampleRate);
bool writeIqMetadata(const std::filesystem::path& iqPath, double centerHz, double sampleRate,
                     IqFormat format, const std::string& notes = {});
bool readIqMetadata(const std::filesystem::path& iqPath, double& centerHz, double& sampleRate,
                    IqFormat& format);

}  // namespace nesdr
