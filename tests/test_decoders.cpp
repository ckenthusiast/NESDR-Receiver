#include "test_api.hpp"

#include "decode/adsb_decoder.hpp"
#include "decode/aprs_decoder.hpp"
#include "decode/cw_decoder.hpp"
#include "decode/decoder_hub.hpp"
#include "decode/pocsag_decoder.hpp"
#include "decode/rtty_decoder.hpp"
#include "dsp/demodulator.hpp"
#include "dsp/rds.hpp"
#include "sdr/simulated_source.hpp"

#include <algorithm>
#include <string>
#include <vector>

void test_decoders() {
    using namespace nesdr;

    {
        const double fs = 48000.0;
        auto audio = encodeMorse("CQ NESDR", fs, 20.0, 700.0);
        CwDecoder dec;
        dec.reset();
        dec.pushAudio(audio.data(), audio.size(), fs);
        check(dec.text().find("CQ") != std::string::npos, "CW decoder reads CQ");
        check(dec.text().find("NESDR") != std::string::npos, "CW decoder reads NESDR");
    }

    {
        auto frame = buildAx25Ui("APRS", "NESDR-1", "!5150.00N/00010.00W-Sim APRS");
        AprsFrame parsed;
        check(decodeAx25(frame.data(), frame.size(), parsed), "AX.25 CRC and address decode");
        check(parsed.source.find("NESDR") != std::string::npos, "AX.25 source callsign");
        check(parsed.info.find("Sim APRS") != std::string::npos, "AX.25 info text");
        const double fs = 48000.0;
        auto audio = modulateAprs(frame, fs);
        AprsDecoder dec;
        dec.reset();
        // A little leading silence so the correlator settles.
        std::vector<float> padded(2000, 0.0f);
        padded.insert(padded.end(), audio.begin(), audio.end());
        dec.pushAudio(padded.data(), padded.size(), fs);
        check(!dec.frames().empty(), "APRS AFSK decoder recovers a frame");
        if (!dec.frames().empty()) {
            check(dec.frames().back().info.find("Sim APRS") != std::string::npos, "APRS info text decoded");
        }
    }

    {
        auto words = encodePocsagAlpha(123456, "NESDR PAGER");
        check(words.size() == 16, "POCSAG batch has 16 codewords");
        const double fs = 48000.0;
        auto audio = modulatePocsag(words, fs, 1200);
        PocsagDecoder dec;
        dec.reset();
        dec.pushAudio(audio.data(), audio.size(), fs);
        check(dec.lastMessage().find("NESDR PAGER") != std::string::npos, "POCSAG alpha message decoded");
    }

    {
        const double fs = 48000.0;
        auto audio = encodeRtty("RYRY NESDR", fs);
        RttyDecoder dec;
        dec.reset();
        dec.pushAudio(audio.data(), audio.size(), fs);
        check(dec.text().find("NESDR") != std::string::npos, "RTTY Baudot text decoded");
    }

    {
        auto frame = buildAdsbIdent(0x4CA7B3, "NESDR1");
        check(modesCrc24(frame.data(), 14) == 0, "ADS-B CRC residue is zero");
        auto iq = modulateAdsb(frame, 2.0e6);
        AdsbDecoder dec;
        dec.reset();
        dec.pushIq(iq.data(), iq.size(), 2.0e6);
        check(!dec.messages().empty(), "ADS-B decoder finds DF17 frame");
        if (!dec.messages().empty()) {
            check(dec.messages().back().icao == 0x4CA7B3, "ADS-B ICAO address");
            check(dec.messages().back().callsign.find("NESDR1") != std::string::npos, "ADS-B callsign");
        }
    }

    {
        RdsEncoder enc;
        enc.setPs("SIM FM 1");
        enc.setRadioText("NESDR simulated broadcast");
        const double fs = 171000.0;
        std::vector<float> mpx(static_cast<size_t>(fs) * 3, 0.0f);
        enc.addToMpx(mpx.data(), mpx.size(), fs, 0.2f);
        RdsDecoder dec;
        dec.reset();
        dec.pushMpx(mpx.data(), mpx.size(), fs);
        check(dec.ps().find("SIM FM 1") != std::string::npos, "RDS still decodes inside decoder suite");
    }

    {
        SimulatedSource sim;
        sim.setRealtime(false);
        sim.setNoiseSigma(0.004f);
        check(sim.open(), "simulated source opens for live decoder hub");
        DecoderHub hub;
        Demodulator demod;
        CleanConfig clean;
        clean.autoClean = true;
        clean.noiseBlanker = true;
        clean.mpxLowpass = true;
        clean.adaptiveHiCut = true;
        clean.nr = NrMode::Auto;
        demod.setClean(clean);

        auto feed = [&](double center, double vfo, DemodMode mode, float bw, double rate, double seconds) {
            sim.setSampleRate(rate);
            sim.setCenterFrequency(center);
            DemodConfig dc;
            dc.mode = mode;
            dc.bandwidthHz = bw;
            dc.agc = mode != DemodMode::CW;
            dc.squelchEnabled = false;
            dc.volume = 1.0f;
            dc.deemphasisUs = 50.0f;
            demod.configure(rate, dc);
            demod.setClean(clean);
            demod.setVfoOffset(vfo - center);
            hub.setFrequency(vfo, mode);
            std::vector<Complex> iq(16384);
            std::vector<float> audio(16384);
            const int blocks = std::max(1, static_cast<int>(seconds * rate / 16384.0));
            for (int i = 0; i < blocks; ++i) {
                sim.read(iq.data(), iq.size());
                hub.setFrequency(vfo + ((i % 2) ? 180.0 : -120.0), mode);  // AFC-sized nudges must not reset
                hub.pushIq(iq.data(), iq.size(), rate);
                demod.process(iq.data(), iq.size(), audio.data(), audio.size());
                if (mode == DemodMode::WFM && !demod.mpx().empty()) {
                    hub.pushMpx(demod.mpx().data(), demod.mpx().size(), demod.ifRate());
                }
                const auto& decoded = demod.decoderAudio();
                if (!decoded.empty()) hub.pushAudio(decoded.data(), decoded.size(), Demodulator::kAudioRate);
            }
        };

        auto has = [&](const char* proto, const char* needle) {
            for (const auto& m : hub.messages()) {
                if (m.protocol == proto && m.text.find(needle) != std::string::npos) return true;
            }
            return false;
        };

        feed(100.0e6, 100.2e6, DemodMode::WFM, 180000.0f, 2.4e6, 4.0);
        check(has("RDS", "SIM FM"), "live simulated RDS reaches the message log");
        feed(7.030e6, 7.030e6, DemodMode::CW, 1800.0f, 2.4e6, 6.0);
        check(has("CW", "NESDR") || has("CW", "CQ"), "live simulated CW reaches the message log");
        feed(14.085e6, 14.085e6, DemodMode::USB, 2700.0f, 2.4e6, 4.0);
        check(has("RTTY", "NESDR") || has("RTTY", "RY"), "live simulated RTTY reaches the message log");
        feed(144.800e6, 144.800e6, DemodMode::NFM, 12500.0f, 2.4e6, 3.0);
        check(has("APRS", "NESDR") || has("APRS", "APRS"), "live simulated APRS reaches the message log");
        feed(153.350e6, 153.350e6, DemodMode::NFM, 12500.0f, 2.4e6, 3.2);
        check(has("POCSAG", "PAGER") || has("POCSAG", "123456"), "live simulated POCSAG reaches the message log");
        feed(1090.0e6, 1090.0e6, DemodMode::AM, 2.0e6f, 2.048e6, 1.5);
        check(has("ADS-B", "NESDR1") || has("ADS-B", "4CA7B3"), "live simulated ADS-B reaches the message log");
        sim.close();
    }
}
