#include "sdr/rtl_sdr_source.hpp"

#include <cmath>

namespace nesdr {

RtlSdrSource::RtlSdrSource(int deviceIndex) : index_(deviceIndex) {}

RtlSdrSource::~RtlSdrSource() {
    close();
}

std::string RtlSdrSource::name() const {
    return "RTL-SDR #" + std::to_string(index_);
}

bool RtlSdrSource::open() {
    close();
    auto& loader = RtlLoader::instance();
    if (!loader.available()) {
        lastError_ = loader.error().empty() ? "librtlsdr unavailable" : loader.error();
        return false;
    }
    const auto& api = loader.api();
    if (api.open(&dev_, static_cast<uint32_t>(index_)) != 0 || !dev_) {
        lastError_ = "Failed to open RTL-SDR device";
        dev_ = nullptr;
        return false;
    }
    api.set_sample_rate(dev_, static_cast<uint32_t>(sampleRate_));
    api.set_freq_correction(dev_, ppm_);
    // Direct sampling must be selected before the tuner is asked to lock.
    api.set_direct_sampling(dev_, static_cast<int>(direct_));
    api.set_center_freq(dev_, static_cast<uint32_t>(centerHz_));
    api.set_tuner_gain_mode(dev_, gainAuto_ ? 0 : 1);
    if (!gainAuto_) {
        api.set_tuner_gain(dev_, static_cast<int>(std::lround(gainDb_ * 10.0f)));
    }
    api.set_agc_mode(dev_, rtlAgc_ ? 1 : 0);
    api.set_offset_tuning(dev_, offsetTuning_ ? 1 : 0);
    api.reset_buffer(dev_);
    readErrors_ = 0;
    disconnected_ = false;
    lastError_.clear();
    return true;
}

void RtlSdrSource::close() {
    if (dev_) {
        RtlLoader::instance().api().close(dev_);
        dev_ = nullptr;
    }
    readErrors_ = 0;
    disconnected_ = false;
}

bool RtlSdrSource::setCenterFrequency(double hz) {
    centerHz_ = hz;
    if (!dev_) {
        return true;
    }
    return RtlLoader::instance().api().set_center_freq(dev_, static_cast<uint32_t>(std::llround(hz))) == 0;
}

bool RtlSdrSource::setSampleRate(double sps) {
    sampleRate_ = sps;
    if (!dev_) {
        return true;
    }
    return RtlLoader::instance().api().set_sample_rate(dev_, static_cast<uint32_t>(std::llround(sps))) == 0;
}

bool RtlSdrSource::setGainAuto(bool automatic) {
    gainAuto_ = automatic;
    if (!dev_) {
        return true;
    }
    return RtlLoader::instance().api().set_tuner_gain_mode(dev_, automatic ? 0 : 1) == 0;
}

bool RtlSdrSource::setRtlAgc(bool on) {
    rtlAgc_ = on;
    if (!dev_) {
        return true;
    }
    return RtlLoader::instance().api().set_agc_mode(dev_, on ? 1 : 0) == 0;
}

bool RtlSdrSource::setGainDb(float db) {
    gainDb_ = db;
    if (!dev_ || gainAuto_) {
        return true;
    }
    return RtlLoader::instance().api().set_tuner_gain(dev_, static_cast<int>(std::lround(db * 10.0f))) == 0;
}

std::vector<float> RtlSdrSource::gainSteps() const {
    std::vector<float> steps;
    if (dev_) {
        const auto& api = RtlLoader::instance().api();
        const int n = api.get_tuner_gains(dev_, nullptr);
        if (n > 0) {
            std::vector<int> tenths(static_cast<size_t>(n));
            api.get_tuner_gains(dev_, tenths.data());
            for (int g : tenths) {
                steps.push_back(static_cast<float>(g) / 10.0f);
            }
            return steps;
        }
    }
    for (int g : r820tGainTenths()) {
        steps.push_back(static_cast<float>(g) / 10.0f);
    }
    return steps;
}

bool RtlSdrSource::setPpm(int ppm) {
    ppm_ = ppm;
    if (!dev_) {
        return true;
    }
    const int rc = RtlLoader::instance().api().set_freq_correction(dev_, ppm);
    // librtlsdr returns -2 when the value is unchanged.
    return rc == 0 || rc == -2;
}

bool RtlSdrSource::setDirectSampling(DirectSampling mode) {
    const DirectSampling previous = direct_;
    direct_ = mode;
    if (!dev_) {
        return true;
    }
    auto& api = RtlLoader::instance().api();
    const bool ok = api.set_direct_sampling(dev_, static_cast<int>(mode)) == 0;
    // Leaving direct sampling hands the signal back to the R820T2. Re-apply
    // frequency and gain so the PLL locks again on VHF/UHF.
    if (mode == DirectSampling::Disabled && previous != DirectSampling::Disabled) {
        api.set_center_freq(dev_, static_cast<uint32_t>(std::llround(centerHz_)));
        api.set_tuner_gain_mode(dev_, gainAuto_ ? 0 : 1);
        if (!gainAuto_) {
            api.set_tuner_gain(dev_, static_cast<int>(std::lround(gainDb_ * 10.0f)));
        }
        api.reset_buffer(dev_);
    }
    return ok;
}

bool RtlSdrSource::setOffsetTuning(bool on) {
    offsetTuning_ = on;
    if (!dev_) {
        return true;
    }
    return RtlLoader::instance().api().set_offset_tuning(dev_, on ? 1 : 0) == 0;
}

size_t RtlSdrSource::read(Complex* out, size_t n) {
    if (!dev_ || n == 0) {
        return 0;
    }
    raw_.resize(n * 2);
    int nread = 0;
    const int rc = RtlLoader::instance().api().read_sync(
        dev_, raw_.data(), static_cast<int>(raw_.size()), &nread);
    if (rc != 0) {
        if (++readErrors_ >= 5) {
            disconnected_ = true;
        }
        return 0;
    }
    if (nread <= 0) {
        return 0;
    }
    readErrors_ = 0;
    const size_t samples = static_cast<size_t>(nread / 2);
    for (size_t i = 0; i < samples; ++i) {
        const float iv = (static_cast<float>(raw_[2 * i]) - 127.5f) / 127.5f;
        const float qv = (static_cast<float>(raw_[2 * i + 1]) - 127.5f) / 127.5f;
        out[i] = Complex(iv, qv);
    }
    return samples;
}

}  // namespace nesdr
