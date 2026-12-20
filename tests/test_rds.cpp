#include "test_api.hpp"

#include "dsp/demodulator.hpp"
#include "dsp/rds.hpp"
#include "sdr/simulated_source.hpp"

#include <cmath>
#include <string>
#include <vector>

void test_rds() {
    using namespace nesdr;

    const uint16_t data = 0x1234;
    const uint32_t block = rdsEncodeBlock(data, 0x0FC);
    uint16_t decoded = 0;
    check(rdsDecodeBlock(block, 0x0FC, decoded) && decoded == data, "RDS block round trip");
    check(!rdsDecodeBlock(block ^ 0x1u, 0x0FC, decoded), "RDS syndrome rejects a flipped bit");

    RdsEncoder enc;
    enc.setPs("SIM FM 1");
    enc.setRadioText("NESDR simulated broadcast");
    const double fs = 171000.0;
    const int seconds = 3;
    std::vector<float> mpx(static_cast<size_t>(fs) * seconds, 0.0f);
    enc.addToMpx(mpx.data(), mpx.size(), fs, 0.2f);

    RdsDecoder dec;
    dec.reset();
    dec.pushMpx(mpx.data(), mpx.size(), fs);
    check(dec.synced(), "RDS decoder achieves syndrome sync");
    check(dec.goodGroups() > 4, "RDS decoder accepts multiple groups");
    check(dec.ps().find("SIM FM 1") != std::string::npos, "RDS PS name decoded from synthetic MPX");
    check(dec.radioText().find("NESDR simulated") != std::string::npos, "RDS Radio Text decoded from synthetic MPX");

    SimulatedSource sim;
    sim.setRealtime(false);
    sim.setNoiseSigma(0.005f);
    check(sim.open(), "simulated source opens for RDS");
    sim.setCenterFrequency(100.0e6);
    sim.setSampleRate(2.4e6);

    Demodulator demod;
    DemodConfig dc;
    dc.mode = DemodMode::WFM;
    dc.bandwidthHz = 180000;
    dc.agc = false;
    dc.squelchEnabled = false;
    dc.volume = 1.0f;
    demod.configure(sim.sampleRate(), dc);
    demod.setVfoOffset(100.2e6 - sim.centerFrequency());

    RdsDecoder live;
    live.reset();
    std::vector<Complex> iq(16384);
    std::vector<float> audio(16384);
    for (int i = 0; i < 280; ++i) {
        sim.read(iq.data(), iq.size());
        demod.process(iq.data(), iq.size(), audio.data(), audio.size());
        if (!demod.mpx().empty()) {
            live.pushMpx(demod.mpx().data(), demod.mpx().size(), demod.ifRate());
        }
    }
    check(live.ps().find("SIM FM") != std::string::npos, "simulated WFM RDS PS decoded end to end");
    sim.close();
}
