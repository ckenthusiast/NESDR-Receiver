#include "sdr/iq_file_source.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>
#include <vector>

namespace nesdr {

IqFormat guessIqFormat(const std::filesystem::path& path) {
    auto ext = path.extension().string();
    for (char& c : ext) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    if (ext == ".cu8" || ext == ".bin" || ext == ".data") return IqFormat::CU8;
    if (ext == ".cs16" || ext == ".sc16") return IqFormat::CS16;
    if (ext == ".wav") return IqFormat::WAV;
    return IqFormat::CF32;
}

IqFileSource::~IqFileSource() {
    close();
}

std::string IqFileSource::name() const {
    return path_.empty() ? "IQ File" : path_.filename().string();
}

bool IqFileSource::load(const std::filesystem::path& path, IqFormat format) {
    close();
    path_ = path;
    format_ = format;
    double c = centerHz_;
    double r = sampleRate_;
    IqFormat metaFmt = format_;
    if (readIqMetadata(path, c, r, metaFmt)) {
        centerHz_ = c;
        sampleRate_ = r;
        format_ = metaFmt;
    } else {
        format_ = format;
    }
    return open();
}

bool IqFileSource::open() {
    close();
    if (path_.empty()) {
        return false;
    }
    if (format_ == IqFormat::WAV) {
        if (!wav_.open(path_)) {
            return false;
        }
        frames_ = wav_.info().frames;
        if (wav_.info().sampleRate > 0) {
            sampleRate_ = wav_.info().sampleRate;
        }
    } else {
#ifdef _WIN32
        fp_ = _wfopen(path_.wstring().c_str(), L"rb");
#else
        fp_ = std::fopen(path_.string().c_str(), "rb");
#endif
        if (!fp_) {
            return false;
        }
        std::fseek(fp_, 0, SEEK_END);
        const long bytes = std::ftell(fp_);
        std::fseek(fp_, 0, SEEK_SET);
        int bpf = 8;
        if (format_ == IqFormat::CU8) bpf = 2;
        if (format_ == IqFormat::CS16) bpf = 4;
        frames_ = bytes > 0 ? static_cast<uint64_t>(bytes / bpf) : 0;
    }
    pos_ = 0;
    open_ = frames_ > 0;
    playing_ = open_;
    return open_;
}

void IqFileSource::close() {
    if (fp_) {
        std::fclose(fp_);
        fp_ = nullptr;
    }
    wav_.close();
    open_ = false;
    playing_ = false;
}

bool IqFileSource::setCenterFrequency(double hz) {
    centerHz_ = hz;
    return true;
}

bool IqFileSource::setSampleRate(double sps) {
    if (sps > 0.0) {
        sampleRate_ = sps;
    }
    return true;
}

void IqFileSource::play() { playing_ = open_; }
void IqFileSource::pause() { playing_ = false; }
void IqFileSource::stop() {
    playing_ = false;
    seekFraction(0.0);
}

bool IqFileSource::seekFraction(double frac) {
    if (!open_ || frames_ == 0) {
        return false;
    }
    frac = std::clamp(frac, 0.0, 1.0);
    pos_ = static_cast<uint64_t>(frac * static_cast<double>(frames_ - 1));
    if (format_ == IqFormat::WAV) {
        return wav_.seekFrame(pos_);
    }
    int bpf = 8;
    if (format_ == IqFormat::CU8) bpf = 2;
    if (format_ == IqFormat::CS16) bpf = 4;
    std::fseek(fp_, static_cast<long>(pos_ * static_cast<uint64_t>(bpf)), SEEK_SET);
    return true;
}

double IqFileSource::progress() const {
    return frames_ > 0 ? static_cast<double>(pos_) / static_cast<double>(frames_) : 0.0;
}

bool IqFileSource::readRaw(Complex* out, size_t n, size_t& got) {
    got = 0;
    if (format_ == IqFormat::WAV) {
        std::vector<float> tmp(n * 2);
        const size_t frames = wav_.readInterleaved(tmp.data(), n);
        const int ch = wav_.info().channels;
        for (size_t i = 0; i < frames; ++i) {
            const float iv = tmp[i * static_cast<size_t>(ch)];
            const float qv = ch > 1 ? tmp[i * static_cast<size_t>(ch) + 1] : 0.0f;
            out[i] = Complex(iv, qv);
        }
        got = frames;
        pos_ = wav_.tellFrame();
        return true;
    }
    if (!fp_) {
        return false;
    }
    if (format_ == IqFormat::CF32) {
        std::vector<float> tmp(n * 2);
        const size_t nread = std::fread(tmp.data(), sizeof(float), n * 2, fp_);
        got = nread / 2;
        for (size_t i = 0; i < got; ++i) {
            out[i] = Complex(tmp[2 * i], tmp[2 * i + 1]);
        }
    } else if (format_ == IqFormat::CU8) {
        std::vector<uint8_t> tmp(n * 2);
        const size_t nread = std::fread(tmp.data(), 1, n * 2, fp_);
        got = nread / 2;
        for (size_t i = 0; i < got; ++i) {
            out[i] = Complex((tmp[2 * i] - 127.5f) / 127.5f, (tmp[2 * i + 1] - 127.5f) / 127.5f);
        }
    } else {
        std::vector<int16_t> tmp(n * 2);
        const size_t nread = std::fread(tmp.data(), sizeof(int16_t), n * 2, fp_);
        got = nread / 2;
        for (size_t i = 0; i < got; ++i) {
            out[i] = Complex(tmp[2 * i] / 32768.0f, tmp[2 * i + 1] / 32768.0f);
        }
    }
    pos_ += got;
    return true;
}

size_t IqFileSource::read(Complex* out, size_t n) {
    if (!open_ || n == 0) {
        return 0;
    }
    if (!playing_) {
        std::fill(out, out + n, Complex(0.0f, 0.0f));
        if (realtime_) {
            std::this_thread::sleep_for(std::chrono::duration<double>(static_cast<double>(n) / sampleRate_));
        }
        return n;
    }
    size_t total = 0;
    while (total < n) {
        size_t got = 0;
        readRaw(out + total, n - total, got);
        total += got;
        if (got == 0) {
            if (loop_) {
                seekFraction(0.0);
                playing_ = true;
            } else {
                playing_ = false;
                std::fill(out + total, out + n, Complex(0.0f, 0.0f));
                total = n;
                break;
            }
        }
    }
    if (realtime_) {
        std::this_thread::sleep_for(std::chrono::duration<double>(static_cast<double>(n) / sampleRate_));
    }
    return n;
}

}  // namespace nesdr
