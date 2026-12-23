#include "decode/decoder_hub.hpp"

#include <cmath>

namespace nesdr {

static bool nearHz(double a, double b, double tol) { return std::fabs(a - b) <= tol; }

void DecoderHub::setFrequency(double hz, DemodMode mode) {
    std::lock_guard<std::mutex> lock(mu_);
    // AFC nudges the VFO by tens or hundreds of hertz. Resetting on those
    // corrections prevented RDS and the audio decoders from ever locking.
    if (std::fabs(hz - freqHz_) > 2500.0 || mode != mode_) {
        cw_.reset();
        aprs_.reset();
        pocsag_.reset();
        rtty_.reset();
        adsb_.reset();
        ft8_.reset();
        rds_.reset();
        lastRds_.clear();
        lastCw_.clear();
        lastRtty_.clear();
        aprsSeen_ = pocsagSeen_ = adsbSeen_ = ft8Seen_ = 0;
    }
    freqHz_ = hz;
    mode_ = mode;
}

void DecoderHub::setToggles(const DecoderToggles& t) {
    std::lock_guard<std::mutex> lock(mu_);
    toggles_ = t;
}

void DecoderHub::setHamReceive(bool on) {
    std::lock_guard<std::mutex> lock(mu_);
    if (hamReceive_ == on) return;
    hamReceive_ = on;
    ft8_.reset();
    ft8Seen_ = 0;
}

void DecoderHub::setLevels(float snrDb, float strengthDb) {
    std::lock_guard<std::mutex> lock(mu_);
    snrDb_ = snrDb;
    strengthDb_ = strengthDb;
}

bool DecoderHub::want(const char* protocol) const {
    const std::string p = protocol;
    bool enabled = true;
    if (p == "RDS") enabled = toggles_.rds;
    else if (p == "CW") enabled = toggles_.cw;
    else if (p == "APRS") enabled = toggles_.aprs;
    else if (p == "POCSAG") enabled = toggles_.pocsag;
    else if (p == "RTTY") enabled = toggles_.rtty;
    else if (p == "ADS-B") enabled = toggles_.adsb;
    else if (p == "FT8") enabled = toggles_.ft8;
    if (!enabled) return false;
    if (p == "FT8") return hamReceive_ && mode_ == DemodMode::USB;
    if (hamReceive_) {
        if (p == "CW") return mode_ == DemodMode::CW || mode_ == DemodMode::USB || mode_ == DemodMode::LSB;
        if (p == "APRS") return mode_ == DemodMode::NFM;
        if (p == "RTTY") return mode_ == DemodMode::USB || mode_ == DemodMode::LSB;
        if (p == "RDS" || p == "POCSAG" || p == "ADS-B") return false;
    }
    if (!toggles_.autoDetect) return true;
    if (p == "RDS") return mode_ == DemodMode::WFM && freqHz_ >= 87.5e6 && freqHz_ <= 108.0e6;
    if (p == "CW") return mode_ == DemodMode::CW || nearHz(freqHz_, 7.030e6, 6000.0) || nearHz(freqHz_, 14.060e6, 6000.0);
    if (p == "APRS") return nearHz(freqHz_, 144.800e6, 10000.0) || nearHz(freqHz_, 144.390e6, 10000.0);
    if (p == "POCSAG")
        return nearHz(freqHz_, 153.350e6, 20000.0) || nearHz(freqHz_, 466.075e6, 20000.0) ||
               nearHz(freqHz_, 929.612e6, 25000.0);
    if (p == "RTTY")
        return nearHz(freqHz_, 14.085e6, 8000.0) || nearHz(freqHz_, 7.040e6, 6000.0) ||
               nearHz(freqHz_, 21.080e6, 6000.0);
    if (p == "ADS-B") return nearHz(freqHz_, 1090.0e6, 1.2e6);
    return false;
}

static std::string printableText(std::string text) {
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text) {
        if (c == '\t' || (c >= 32 && c < 127)) out.push_back(static_cast<char>(c));
        else if (c >= 128) out.push_back('?');
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

void DecoderHub::emit(const std::string& protocol, const std::string& textIn) {
    const std::string text = printableText(textIn);
    if (text.empty()) return;
    if (!log_.empty()) {
        auto& last = log_.back();
        if (last.protocol == protocol && std::fabs(last.frequencyHz - freqHz_) < 100.0 &&
            (protocol == "CW" || protocol == "RTTY" || protocol == "RDS")) {
            last.text = text;
            last.timestamp = nowTimestamp();
            last.snrDb = snrDb_;
            last.strengthDb = strengthDb_;
            return;
        }
        if (last.protocol == protocol && last.text == text && std::fabs(last.frequencyHz - freqHz_) < 100.0) return;
    }
    DecodedMessage m;
    m.timestamp = nowTimestamp();
    m.frequencyHz = freqHz_;
    m.protocol = protocol;
    m.snrDb = snrDb_;
    m.strengthDb = strengthDb_;
    m.text = text;
    log_.push_back(std::move(m));
    if (log_.size() > 500) log_.erase(log_.begin(), log_.begin() + 50);
}

void DecoderHub::pushAudio(const float* audio, size_t n, double sampleRate) {
    if (!audio || n == 0) return;
    std::lock_guard<std::mutex> lock(mu_);
    if (want("CW")) {
        cw_.pushAudio(audio, n, sampleRate);
        if (cw_.text() != lastCw_ && cw_.text().size() >= 2) {
            lastCw_ = cw_.text();
            emit("CW", lastCw_);
        }
    }
    if (want("APRS")) {
        aprs_.pushAudio(audio, n, sampleRate);
        while (aprsSeen_ < aprs_.frames().size()) {
            emit("APRS", aprs_.frames()[aprsSeen_].summary);
            ++aprsSeen_;
        }
    }
    if (want("POCSAG")) {
        pocsag_.pushAudio(audio, n, sampleRate);
        while (pocsagSeen_ < pocsag_.messages().size()) {
            emit("POCSAG", pocsag_.messages()[pocsagSeen_]);
            ++pocsagSeen_;
        }
    }
    if (want("RTTY")) {
        rtty_.pushAudio(audio, n, sampleRate);
        if (rtty_.text() != lastRtty_ && rtty_.text().size() >= 2) {
            lastRtty_ = rtty_.text();
            emit("RTTY", lastRtty_);
        }
    }
    if (want("FT8")) {
        ft8_.pushAudio(audio, n, sampleRate);
        while (ft8Seen_ < ft8_.spots().size()) {
            emit("FT8", ft8_.spots()[ft8Seen_].text);
            ++ft8Seen_;
        }
    }
}

void DecoderHub::pushMpx(const float* mpx, size_t n, double sampleRate) {
    if (!mpx || n == 0) return;
    std::lock_guard<std::mutex> lock(mu_);
    if (!want("RDS")) return;
    rds_.pushMpx(mpx, n, sampleRate);
    std::string text = rds_.ps();
    const std::string rt = rds_.radioText();
    if (!rt.empty()) {
        if (!text.empty()) text += " | ";
        text += rt;
    }
    if (text != lastRds_ && text.find_first_not_of(" |") != std::string::npos) {
        lastRds_ = text;
        emit("RDS", text);
    }
}

void DecoderHub::pushIq(const Complex* iq, size_t n, double sampleRate) {
    if (!iq || n == 0) return;
    std::lock_guard<std::mutex> lock(mu_);
    if (!want("ADS-B")) return;
    adsb_.pushIq(iq, n, sampleRate);
    while (adsbSeen_ < adsb_.messages().size()) {
        emit("ADS-B", adsb_.messages()[adsbSeen_].summary);
        ++adsbSeen_;
    }
}

std::vector<DecodedMessage> DecoderHub::messages() const {
    std::lock_guard<std::mutex> lock(mu_);
    return log_;
}

void DecoderHub::retainLatestPerProtocol() {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<DecodedMessage> kept;
    for (auto it = log_.rbegin(); it != log_.rend(); ++it) {
        bool seen = false;
        for (const auto& k : kept) {
            if (k.protocol == it->protocol) seen = true;
        }
        if (!seen) kept.push_back(*it);
    }
    log_.assign(kept.rbegin(), kept.rend());
}

void DecoderHub::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    log_.clear();
}

bool DecoderHub::holdingDigital() const {
    std::lock_guard<std::mutex> lock(mu_);
    return want("CW") || want("APRS") || want("POCSAG") || want("RTTY") || want("ADS-B") || want("FT8");
}

std::string DecoderHub::rdsPs() const {
    std::lock_guard<std::mutex> lock(mu_);
    return rds_.ps();
}

std::string DecoderHub::rdsText() const {
    std::lock_guard<std::mutex> lock(mu_);
    return rds_.radioText();
}

}  // namespace nesdr
