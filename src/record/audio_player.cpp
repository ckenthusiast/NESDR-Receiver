#include "record/audio_player.hpp"

#include <algorithm>
#include <system_error>

namespace nesdr {

bool AudioPlayer::load(const std::filesystem::path& path) {
    stop();
    reader_.close();
    path_ = path;
    return reader_.open(path);
}

void AudioPlayer::play() {
    if (reader_.isOpen()) {
        playing_ = true;
    }
}

void AudioPlayer::pause() { playing_ = false; }

void AudioPlayer::stop() {
    playing_ = false;
    if (reader_.isOpen()) {
        reader_.seekFrame(0);
    }
}

bool AudioPlayer::seekFraction(double frac) {
    if (!reader_.isOpen()) {
        return false;
    }
    frac = std::clamp(frac, 0.0, 1.0);
    const uint64_t frame = static_cast<uint64_t>(frac * static_cast<double>(reader_.info().frames));
    return reader_.seekFrame(frame);
}

double AudioPlayer::progress() const {
    if (!reader_.isOpen() || reader_.info().frames == 0) {
        return 0.0;
    }
    return static_cast<double>(reader_.tellFrame()) / static_cast<double>(reader_.info().frames);
}

double AudioPlayer::positionSec() const {
    if (!reader_.isOpen() || reader_.info().sampleRate <= 0) {
        return 0.0;
    }
    return static_cast<double>(reader_.tellFrame()) / reader_.info().sampleRate;
}

size_t AudioPlayer::pull(float* out, size_t n) {
    if (!playing_ || !reader_.isOpen()) {
        std::fill(out, out + n, 0.0f);
        return 0;
    }
    const size_t got = reader_.readFloat(out, n);
    for (size_t i = 0; i < got; ++i) {
        out[i] *= volume_;
    }
    if (got < n) {
        std::fill(out + got, out + n, 0.0f);
        playing_ = false;
    }
    return got;
}

static std::vector<RecordingEntry> listByExt(const std::filesystem::path& dir,
                                             const std::vector<std::string>& exts) {
    std::vector<RecordingEntry> out;
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) {
        return out;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        auto ext = entry.path().extension().string();
        for (char& c : ext) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        if (std::find(exts.begin(), exts.end(), ext) == exts.end()) {
            continue;
        }
        RecordingEntry r;
        r.path = entry.path();
        r.name = entry.path().filename().string();
        r.bytes = entry.file_size(ec);
        if (ext == ".wav") {
            WavReader wr;
            if (wr.open(entry.path())) {
                r.durationSec = wr.info().durationSec;
            }
        }
        out.push_back(std::move(r));
    }
    std::sort(out.begin(), out.end(), [](const RecordingEntry& a, const RecordingEntry& b) {
        return a.name > b.name;
    });
    return out;
}

std::vector<RecordingEntry> listAudioRecordings(const std::filesystem::path& dir) {
    return listByExt(dir, {".wav"});
}

std::vector<RecordingEntry> listIqRecordings(const std::filesystem::path& dir) {
    return listByExt(dir, {".wav", ".cf32", ".cu8", ".cs16", ".bin"});
}

}  // namespace nesdr
