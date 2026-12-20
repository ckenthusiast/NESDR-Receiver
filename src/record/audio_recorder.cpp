#include "record/audio_recorder.hpp"
#include "util/paths.hpp"

namespace nesdr {

bool AudioRecorder::start(const std::filesystem::path& dir, int sampleRate) {
    ensureDir(dir);
    return startNamed(dir / timestampFilename("audio", "wav"), sampleRate);
}

bool AudioRecorder::startNamed(const std::filesystem::path& path, int sampleRate) {
    std::lock_guard<std::mutex> lock(mu_);
    writer_.close();
    if (path.has_parent_path()) ensureDir(path.parent_path());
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
