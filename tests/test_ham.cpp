#include "test_api.hpp"

#include "decode/decoder_hub.hpp"
#include "decode/ft8_decoder.hpp"
#include "gui/workspace.hpp"
#include "radio/ham_bands.hpp"

#include <string>

void test_ham() {
    using namespace nesdr;

    const auto eu = hamBandsFor(Region::UkEu);
    const auto us = hamBandsFor(Region::UsNa);
    check(eu.size() >= 14, "UK/EU HAM workspace lists HF through 23 cm");
    check(us.size() >= 14, "US/NA HAM workspace lists HF through 23 cm");

    bool eu160 = false, eu4m = false, eu2m = false, eu23 = false, us4m = false, us125 = false, us2m = false;
    for (const auto& band : eu) {
        if (band.name == "160m") {
            eu160 = true;
            checkNear(band.startHz, 1.810e6, 1.0, "UK/EU 160m starts at 1.810 MHz");
            check(band.mode == DemodMode::LSB, "160m defaults to LSB");
            check(band.direct == DirectSampling::QBranch, "160m uses Q-branch direct sampling");
        }
        if (band.name == "4m") eu4m = true;
        if (band.name == "2m") {
            eu2m = true;
            checkNear(band.endHz, 146.0e6, 1.0, "UK/EU 2m ends at 146 MHz");
            check(band.mode == DemodMode::NFM, "2m defaults to NFM");
            check(band.direct == DirectSampling::Disabled, "2m uses the tuner");
        }
        if (band.name == "20m") check(band.mode == DemodMode::USB, "20m defaults to USB");
        if (band.name == "23cm") {
            eu23 = true;
            check(band.direct == DirectSampling::Disabled, "23cm uses the tuner");
        }
        if (band.name == "10m") check(band.direct == DirectSampling::Disabled, "10m uses the tuner");
    }
    for (const auto& band : us) {
        if (band.name == "4m") us4m = true;
        if (band.name == "1.25m") us125 = true;
        if (band.name == "2m") {
            us2m = true;
            checkNear(band.endHz, 148.0e6, 1.0, "US/NA 2m ends at 148 MHz");
        }
        if (band.name == "80m") checkNear(band.endHz, 4.000e6, 1.0, "US/NA 80m ends at 4.000 MHz");
    }
    check(eu160 && eu4m && eu2m && eu23, "UK/EU HAM bands include 160m, 4m, 2m and 23cm");
    check(!us4m && us125 && us2m, "US/NA HAM bands include 1.25m and omit UK 4m");
    check(defaultHamMode(3.700e6, Region::UkEu) == DemodMode::LSB, "lower HF defaults to LSB");
    check(defaultHamMode(14.200e6, Region::UkEu) == DemodMode::USB, "upper HF defaults to USB");
    check(workspaceForListen(145.500e6) == Workspace::RfScanner, "existing 2 metre listen routing stays on RF Scanner");
    check(workspaceForListen(9.650e6) == Workspace::Sw, "existing shortwave listen routing stays on SW");

    {
        const auto slot = Ft8Decoder::synthesizeSlot("CQ G4ABC IO91");
        check(slot.size() == 15 * 12000, "FT8 test slot is 15 seconds at 12 kHz");
        const auto spots = Ft8Decoder::decodeSlot(slot.data(), slot.size());
        bool found = false;
        for (const auto& spot : spots) {
            if (spot.text.find("G4ABC") != std::string::npos) found = true;
        }
        check(found, "bundled FT8 decoder reads a synthesised CQ");
    }

    {
        DecoderHub hub;
        DecoderToggles tog;
        tog.autoDetect = true;
        tog.ft8 = true;
        hub.setToggles(tog);
        hub.setFrequency(14.074e6, DemodMode::USB);
        check(!hub.hamReceive(), "HAM receive decoding stays off outside the HAM workspace");
        hub.setHamReceive(true);
        check(hub.hamReceive(), "HAM workspace enables HAM receive decoding");
        hub.setHamReceive(false);
        check(!hub.hamReceive(), "leaving HAM restores the previous decoder path");
    }
}
