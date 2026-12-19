#pragma once

#include "audio/wav.hpp"

#include <filesystem>
#include <vector>

namespace nesdr {

struct RecordingEntry {
    std::filesystem::path path;
    std::string name;
    double durationSec = 0.0;
    uint64_t bytes = 0;
};

class AudioPlayer {
public:
    bool load(const std::filesystem::path& path);
    void play();
    void pause();
    void stop();
    bool playing() const { return playing_; }
    bool loaded() const { return reader_.isOpen(); }
    bool seekFraction(double frac);
    double progress() const;
    double durationSec() const { return reader_.info().durationSec; }
    double positionSec() const;
    void setVolume(float v) { volume_ = v; }
    float volume() const { return volume_; }
    size_t pull(float* out, size_t n);
    const std::filesystem::path& path() const { return path_; }
    const WavInfo& info() const { return reader_.info(); }

private:
    WavReader reader_;
    std::filesystem::path path_;
    bool playing_ = false;
    float volume_ = 0.8f;
};

std::vector<RecordingEntry> listAudioRecordings(const std::filesystem::path& dir);
std::vector<RecordingEntry> listIqRecordings(const std::filesystem::path& dir);

}  // namespace nesdr
