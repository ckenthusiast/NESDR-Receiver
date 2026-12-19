#include "audio/wav.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

namespace nesdr {

static void writeU16(FILE* fp, uint16_t v) {
    uint8_t b[2] = {static_cast<uint8_t>(v & 0xff), static_cast<uint8_t>((v >> 8) & 0xff)};
    std::fwrite(b, 1, 2, fp);
}
static void writeU32(FILE* fp, uint32_t v) {
    uint8_t b[4] = {static_cast<uint8_t>(v & 0xff), static_cast<uint8_t>((v >> 8) & 0xff),
                    static_cast<uint8_t>((v >> 16) & 0xff), static_cast<uint8_t>((v >> 24) & 0xff)};
    std::fwrite(b, 1, 4, fp);
}
static uint16_t readU16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}
static uint32_t readU32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
}

bool WavWriter::open(const std::filesystem::path& path, int sampleRate, int channels, int bitsPerSample) {
    close();
    path_ = path;
    sampleRate_ = sampleRate;
    channels_ = channels;
    bits_ = bitsPerSample;
    frames_ = 0;
#ifdef _WIN32
    fp_ = _wfopen(path.wstring().c_str(), L"wb");
#else
    fp_ = std::fopen(path.string().c_str(), "wb");
#endif
    if (!fp_) {
        return false;
    }
    writeHeaderPlaceholder();
    open_ = true;
    return true;
}

void WavWriter::writeHeaderPlaceholder() {
    std::fwrite("RIFF", 1, 4, fp_);
    writeU32(fp_, 0);
    std::fwrite("WAVE", 1, 4, fp_);
    std::fwrite("fmt ", 1, 4, fp_);
    writeU32(fp_, 16);
    writeU16(fp_, 1);
    writeU16(fp_, static_cast<uint16_t>(channels_));
    writeU32(fp_, static_cast<uint32_t>(sampleRate_));
    const uint16_t blockAlign = static_cast<uint16_t>(channels_ * bits_ / 8);
    writeU32(fp_, static_cast<uint32_t>(sampleRate_ * blockAlign));
    writeU16(fp_, blockAlign);
    writeU16(fp_, static_cast<uint16_t>(bits_));
    std::fwrite("data", 1, 4, fp_);
    writeU32(fp_, 0);
}

void WavWriter::patchHeader() {
    if (!fp_) {
        return;
    }
    const uint32_t dataBytes = static_cast<uint32_t>(frames_ * channels_ * bits_ / 8);
    std::fseek(fp_, 4, SEEK_SET);
    writeU32(fp_, 36 + dataBytes);
    std::fseek(fp_, 40, SEEK_SET);
    writeU32(fp_, dataBytes);
    std::fseek(fp_, 0, SEEK_END);
}

bool WavWriter::writeInt16(const int16_t* samples, size_t count) {
    if (!open_ || bits_ != 16) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        writeU16(fp_, static_cast<uint16_t>(samples[i]));
    }
    frames_ += count / static_cast<size_t>(channels_);
    return true;
}

bool WavWriter::writeFloat(const float* samples, size_t count) {
    if (!open_) {
        return false;
    }
    std::vector<int16_t> tmp(count);
    for (size_t i = 0; i < count; ++i) {
        const float s = std::clamp(samples[i], -1.0f, 1.0f);
        tmp[i] = static_cast<int16_t>(std::lrintf(s * 32767.0f));
    }
    return writeInt16(tmp.data(), count);
}

void WavWriter::close() {
    if (fp_) {
        patchHeader();
        std::fclose(fp_);
        fp_ = nullptr;
    }
    open_ = false;
}

uint64_t WavWriter::bytesWritten() const {
    return 44 + frames_ * static_cast<uint64_t>(channels_ * bits_ / 8);
}

double WavWriter::durationSec() const {
    return sampleRate_ > 0 ? static_cast<double>(frames_) / sampleRate_ : 0.0;
}

bool WavReader::open(const std::filesystem::path& path) {
    close();
    path_ = path;
#ifdef _WIN32
    fp_ = _wfopen(path.wstring().c_str(), L"rb");
#else
    fp_ = std::fopen(path.string().c_str(), "rb");
#endif
    if (!fp_) {
        return false;
    }
    uint8_t hdr[12];
    if (std::fread(hdr, 1, 12, fp_) != 12 || std::memcmp(hdr, "RIFF", 4) != 0 ||
        std::memcmp(hdr + 8, "WAVE", 4) != 0) {
        close();
        return false;
    }
    bool gotFmt = false;
    bool gotData = false;
    uint32_t dataSize = 0;
    while (!gotData) {
        uint8_t ch[8];
        if (std::fread(ch, 1, 8, fp_) != 8) {
            break;
        }
        const uint32_t sz = readU32(ch + 4);
        if (std::memcmp(ch, "fmt ", 4) == 0) {
            std::vector<uint8_t> fmt(sz);
            if (std::fread(fmt.data(), 1, sz, fp_) != sz) {
                break;
            }
            info_.channels = readU16(fmt.data() + 2);
            info_.sampleRate = static_cast<int>(readU32(fmt.data() + 4));
            info_.bitsPerSample = readU16(fmt.data() + 14);
            gotFmt = true;
        } else if (std::memcmp(ch, "data", 4) == 0) {
            dataSize = sz;
            dataOffset_ = static_cast<uint64_t>(std::ftell(fp_));
            gotData = true;
            break;
        } else {
            std::fseek(fp_, static_cast<long>(sz), SEEK_CUR);
        }
        if (sz & 1) {
            std::fseek(fp_, 1, SEEK_CUR);
        }
    }
    if (!gotFmt || !gotData || info_.channels <= 0 || info_.bitsPerSample <= 0) {
        close();
        return false;
    }
    const int bytesPerFrame = info_.channels * info_.bitsPerSample / 8;
    info_.frames = bytesPerFrame > 0 ? dataSize / static_cast<uint32_t>(bytesPerFrame) : 0;
    info_.durationSec = info_.sampleRate > 0 ? static_cast<double>(info_.frames) / info_.sampleRate : 0.0;
    pos_ = 0;
    open_ = true;
    return true;
}

void WavReader::close() {
    if (fp_) {
        std::fclose(fp_);
        fp_ = nullptr;
    }
    open_ = false;
}

bool WavReader::seekFrame(uint64_t frame) {
    if (!open_) {
        return false;
    }
    frame = std::min(frame, info_.frames);
    const int bpf = info_.channels * info_.bitsPerSample / 8;
    std::fseek(fp_, static_cast<long>(dataOffset_ + frame * static_cast<uint64_t>(bpf)), SEEK_SET);
    pos_ = frame;
    return true;
}

size_t WavReader::readFloat(float* out, size_t frames) {
    if (!open_ || frames == 0) {
        return 0;
    }
    frames = static_cast<size_t>(std::min<uint64_t>(frames, info_.frames - pos_));
    const int ch = info_.channels;
    const int bits = info_.bitsPerSample;
    size_t produced = 0;
    for (size_t i = 0; i < frames; ++i) {
        float acc = 0.0f;
        for (int c = 0; c < ch; ++c) {
            if (bits == 16) {
                uint8_t b[2];
                if (std::fread(b, 1, 2, fp_) != 2) {
                    return produced;
                }
                const int16_t s = static_cast<int16_t>(readU16(b));
                acc += static_cast<float>(s) / 32768.0f;
            } else if (bits == 8) {
                uint8_t b = 0;
                if (std::fread(&b, 1, 1, fp_) != 1) {
                    return produced;
                }
                acc += (static_cast<float>(b) - 128.0f) / 128.0f;
            } else if (bits == 32) {
                float s = 0.0f;
                if (std::fread(&s, 4, 1, fp_) != 1) {
                    return produced;
                }
                acc += s;
            } else {
                return produced;
            }
        }
        out[produced++] = acc / static_cast<float>(ch);
    }
    pos_ += produced;
    return produced;
}

size_t WavReader::readInterleaved(float* out, size_t frames) {
    if (!open_ || frames == 0) {
        return 0;
    }
    frames = static_cast<size_t>(std::min<uint64_t>(frames, info_.frames - pos_));
    const int ch = info_.channels;
    const int bits = info_.bitsPerSample;
    size_t produced = 0;
    for (size_t i = 0; i < frames; ++i) {
        for (int c = 0; c < ch; ++c) {
            float s = 0.0f;
            if (bits == 16) {
                uint8_t b[2];
                if (std::fread(b, 1, 2, fp_) != 2) {
                    return produced;
                }
                s = static_cast<float>(static_cast<int16_t>(readU16(b))) / 32768.0f;
            } else if (bits == 8) {
                uint8_t b = 0;
                if (std::fread(&b, 1, 1, fp_) != 1) {
                    return produced;
                }
                s = (static_cast<float>(b) - 128.0f) / 128.0f;
            } else if (bits == 32) {
                if (std::fread(&s, 4, 1, fp_) != 1) {
                    return produced;
                }
            } else {
                return produced;
            }
            out[produced * static_cast<size_t>(ch) + static_cast<size_t>(c)] = s;
        }
        ++produced;
    }
    pos_ += produced;
    return produced;
}

std::vector<float> WavReader::readAll() {
    std::vector<float> out(static_cast<size_t>(info_.frames));
    seekFrame(0);
    const size_t n = readFloat(out.data(), out.size());
    out.resize(n);
    return out;
}

bool writeIqWav(const std::filesystem::path& path, const Complex* iq, size_t n, int sampleRate) {
    WavWriter w;
    if (!w.open(path, sampleRate, 2, 16)) {
        return false;
    }
    std::vector<float> interleaved(n * 2);
    for (size_t i = 0; i < n; ++i) {
        interleaved[2 * i] = iq[i].real();
        interleaved[2 * i + 1] = iq[i].imag();
    }
    const bool ok = w.writeFloat(interleaved.data(), interleaved.size());
    w.close();
    return ok;
}

static std::filesystem::path metaPath(const std::filesystem::path& iqPath) {
    return iqPath.string() + ".json";
}

bool writeIqMetadata(const std::filesystem::path& iqPath, double centerHz, double sampleRate,
                     IqFormat format, const std::string& notes) {
    nlohmann::json j;
    j["center_hz"] = centerHz;
    j["sample_rate"] = sampleRate;
    switch (format) {
        case IqFormat::CF32: j["format"] = "CF32"; break;
        case IqFormat::CU8: j["format"] = "CU8"; break;
        case IqFormat::CS16: j["format"] = "CS16"; break;
        case IqFormat::WAV: j["format"] = "WAV"; break;
    }
    j["notes"] = notes;
    std::ofstream out(metaPath(iqPath));
    if (!out) {
        return false;
    }
    out << j.dump(2);
    return true;
}

bool readIqMetadata(const std::filesystem::path& iqPath, double& centerHz, double& sampleRate,
                    IqFormat& format) {
    std::ifstream in(metaPath(iqPath));
    if (!in) {
        return false;
    }
    nlohmann::json j;
    try {
        in >> j;
    } catch (...) {
        return false;
    }
    centerHz = j.value("center_hz", centerHz);
    sampleRate = j.value("sample_rate", sampleRate);
    const std::string f = j.value("format", "CF32");
    if (f == "CU8") format = IqFormat::CU8;
    else if (f == "CS16") format = IqFormat::CS16;
    else if (f == "WAV") format = IqFormat::WAV;
    else format = IqFormat::CF32;
    return true;
}

}  // namespace nesdr
