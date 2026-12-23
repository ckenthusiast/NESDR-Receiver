#pragma once

#include "decode/adsb_decoder.hpp"
#include "decode/aprs_decoder.hpp"
#include "decode/cw_decoder.hpp"
#include "decode/ft8_decoder.hpp"
#include "decode/messages.hpp"
#include "decode/pocsag_decoder.hpp"
#include "decode/rtty_decoder.hpp"
#include "dsp/rds.hpp"
#include "util/types.hpp"

#include <mutex>
#include <string>
#include <vector>

namespace nesdr {

struct DecoderToggles {
    bool autoDetect = true;
    bool rds = true;
    bool cw = true;
    bool aprs = true;
    bool pocsag = true;
    bool rtty = true;
    bool adsb = true;
    bool ft8 = true;
};

class DecoderHub {
public:
    void setFrequency(double hz, DemodMode mode);
    void setToggles(const DecoderToggles& t);
    DecoderToggles toggles() const { return toggles_; }
    void setHamReceive(bool on);
    bool hamReceive() const { return hamReceive_; }
    void setLevels(float snrDb, float strengthDb);

    void pushAudio(const float* audio, size_t n, double sampleRate);
    void pushMpx(const float* mpx, size_t n, double sampleRate);
    void pushIq(const Complex* iq, size_t n, double sampleRate);

    std::vector<DecodedMessage> messages() const;
    void clear();
    void retainLatestPerProtocol();
    std::string rdsPs() const;
    std::string rdsText() const;
    // True when a non-RDS digital decoder is engaged for the current VFO.
    bool holdingDigital() const;

private:
    bool want(const char* protocol) const;
    void emit(const std::string& protocol, const std::string& text);

    mutable std::mutex mu_;
    DecoderToggles toggles_{};
    bool hamReceive_ = false;
    double freqHz_ = 100.2e6;
    DemodMode mode_ = DemodMode::WFM;
    float snrDb_ = 0.0f;
    float strengthDb_ = -120.0f;
    CwDecoder cw_;
    AprsDecoder aprs_;
    PocsagDecoder pocsag_;
    RttyDecoder rtty_;
    AdsbDecoder adsb_;
    Ft8Decoder ft8_;
    RdsDecoder rds_;
    std::string lastRds_;
    std::string lastCw_;
    std::string lastRtty_;
    size_t aprsSeen_ = 0;
    size_t pocsagSeen_ = 0;
    size_t adsbSeen_ = 0;
    size_t ft8Seen_ = 0;
    std::vector<DecodedMessage> log_;
};

}  // namespace nesdr
