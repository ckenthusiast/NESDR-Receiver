#include "record/iq_recorder.hpp"
#include "util/paths.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

namespace nesdr {

bool IqRecorder::start(const std::filesystem::path& dir, IqFormat format, double centerHz, double sampleRate) {
    ensureDir(dir);
    std::string ext = "cf32";
    if (format == IqFormat::CU8) ext = "cu8";
    if (format == IqFormat::CS16) ext = "cs16";
    if (format == IqFormat::WAV) ext = "wav";
    return startNamed(dir / timestampFilename("iq", ext), format, centerHz, sampleRate);
}

bool IqRecorder::startNamed(const std::filesystem::path& path, IqFormat format, double centerHz, double sampleRate) {
    std::lock_guard<std::mutex> lock(mu_);
    stop();
    if (path.has_parent_path()) ensureDir(path.parent_path());
    format_ = format;
    centerHz_ = centerHz;
    sampleRate_ = sampleRate;
    frames_ = 0;
    bytes_ = 0;
    path_ = path;
    if (format == IqFormat::WAV) {
        if (!wav_.open(path_, static_cast<int>(sampleRate), 2, 16)) {
            return false;
        }
    } else {
#ifdef _WIN32
        fp_ = _wfopen(path_.wstring().c_str(), L"wb");
#else
        fp_ = std::fopen(path_.string().c_str(), "wb");
#endif
        if (!fp_) {
            return false;
        }
    }
    writeIqMetadata(path_, centerHz_, sampleRate_, format_, "NESDR Receiver IQ capture");
    recording_ = true;
    return true;
}

void IqRecorder::stop() {
    if (wav_.isOpen()) {
        wav_.close();
    }
    if (fp_) {
        std::fclose(fp_);
        fp_ = nullptr;
    }
    recording_ = false;
}

void IqRecorder::push(const Complex* iq, size_t n) {
    std::lock_guard<std::mutex> lock(mu_);
    if (!recording_ || n == 0) {
        return;
    }
    if (format_ == IqFormat::WAV) {
        std::vector<float> interleaved(n * 2);
        for (size_t i = 0; i < n; ++i) {
            interleaved[2 * i] = iq[i].real();
            interleaved[2 * i + 1] = iq[i].imag();
        }
        wav_.writeFloat(interleaved.data(), interleaved.size());
        bytes_ = wav_.bytesWritten();
    } else if (format_ == IqFormat::CF32) {
        std::vector<float> interleaved(n * 2);
        for (size_t i = 0; i < n; ++i) {
            interleaved[2 * i] = iq[i].real();
            interleaved[2 * i + 1] = iq[i].imag();
        }
        std::fwrite(interleaved.data(), sizeof(float), interleaved.size(), fp_);
        bytes_ += interleaved.size() * sizeof(float);
    } else if (format_ == IqFormat::CU8) {
        std::vector<uint8_t> raw(n * 2);
        for (size_t i = 0; i < n; ++i) {
            const int iv = static_cast<int>(std::lround(std::clamp(iq[i].real(), -1.0f, 1.0f) * 127.5f + 127.5f));
            const int qv = static_cast<int>(std::lround(std::clamp(iq[i].imag(), -1.0f, 1.0f) * 127.5f + 127.5f));
            raw[2 * i] = static_cast<uint8_t>(std::clamp(iv, 0, 255));
            raw[2 * i + 1] = static_cast<uint8_t>(std::clamp(qv, 0, 255));
        }
        std::fwrite(raw.data(), 1, raw.size(), fp_);
        bytes_ += raw.size();
    } else {
        std::vector<int16_t> raw(n * 2);
        for (size_t i = 0; i < n; ++i) {
            raw[2 * i] = static_cast<int16_t>(std::lrintf(std::clamp(iq[i].real(), -1.0f, 1.0f) * 32767.0f));
            raw[2 * i + 1] = static_cast<int16_t>(std::lrintf(std::clamp(iq[i].imag(), -1.0f, 1.0f) * 32767.0f));
        }
        std::fwrite(raw.data(), sizeof(int16_t), raw.size(), fp_);
        bytes_ += raw.size() * sizeof(int16_t);
    }
    frames_ += n;
}

double IqRecorder::durationSec() const {
    return sampleRate_ > 0.0 ? static_cast<double>(frames_) / sampleRate_ : 0.0;
}

}  // namespace nesdr
