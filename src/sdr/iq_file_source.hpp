#pragma once

#include "audio/wav.hpp"
#include "sdr/sdr_source.hpp"

#include <cstdio>
#include <filesystem>

namespace nesdr {

class IqFileSource : public ISdrSource {
public:
    IqFileSource() = default;
    ~IqFileSource() override;

    bool load(const std::filesystem::path& path, IqFormat format = IqFormat::CF32);

    SourceKind kind() const override { return SourceKind::IqFile; }
    std::string name() const override;
    bool open() override;
    void close() override;
    bool isOpen() const override { return open_; }

    bool setCenterFrequency(double hz) override;
    double centerFrequency() const override { return centerHz_; }
    bool setSampleRate(double sps) override;
    double sampleRate() const override { return sampleRate_; }
    void setRealtime(bool on) override { realtime_ = on; }

    size_t read(Complex* out, size_t n) override;

    void play();
    void pause();
    void stop();
    bool playing() const { return playing_; }
    void setLoop(bool on) { loop_ = on; }
    bool loop() const { return loop_; }
    bool seekFraction(double frac);
    double progress() const;
    uint64_t totalFrames() const { return frames_; }
    uint64_t position() const { return pos_; }
    const std::filesystem::path& path() const { return path_; }
    IqFormat format() const { return format_; }

private:
    bool readRaw(Complex* out, size_t n, size_t& got);

    std::filesystem::path path_;
    IqFormat format_ = IqFormat::CF32;
    bool open_ = false;
    bool playing_ = false;
    bool loop_ = true;
    bool realtime_ = true;
    double centerHz_ = 100.0e6;
    double sampleRate_ = 2.4e6;
    uint64_t frames_ = 0;
    uint64_t pos_ = 0;
    FILE* fp_ = nullptr;
    WavReader wav_;
};

IqFormat guessIqFormat(const std::filesystem::path& path);

}  // namespace nesdr
