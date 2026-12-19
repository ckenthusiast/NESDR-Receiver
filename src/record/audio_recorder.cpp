#include "record/audio_recorder.hpp"
#include "util/paths.hpp"

namespace nesdr {

bool AudioRecorder::start(const std::filesystem::path& dir, int sampleRate) {
    std::lock_guard<std::mutex> lock(mu_);
    writer_.close();
    ensureDir(dir);
    const auto path = dir / timestampFilename("audio", "wav");
    return writer_.open(path, sampleRate, 1, 16);
}

void AudioRecorder::stop() {
    std::lock_guard<std::mutex> lock(mu_);
    writer_.close();
}

void AudioRecorder::push(const float* samples, size_t n, bool squelchOpen) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!writer_.isOpen()) {
        return;
    }
    if (squelchTriggered_ && !squelchOpen) {
        return;
    }
    writer_.writeFloat(samples, n);
}

}  // namespace nesdr
