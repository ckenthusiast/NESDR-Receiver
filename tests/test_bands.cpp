#include "test_api.hpp"

#include "radio/band_plan.hpp"

#include <cmath>

void test_bands() {
    using namespace nesdr;
    const BandPlan* euFm = findBandPlan("eu-fm");
    const BandPlan* usFm = findBandPlan("us-fm");
    check(euFm && usFm, "UK/EU and US/NA FM band plans exist");
    if (euFm) {
        checkNear(euFm->startHz, 87.5e6, 1.0, "UK FM start");
        checkNear(euFm->endHz, 108.0e6, 1.0, "UK FM end");
        checkNear(euFm->stepHz, 100e3, 1.0, "UK FM 100 kHz grid");
        checkNear(euFm->deemphasisUs, 50.0, 0.1, "UK FM 50 us");
        check(euFm->mode == DemodMode::WFM, "UK FM is WFM");
    }
    if (usFm) {
        checkNear(usFm->startHz, 87.9e6, 1.0, "US FM start");
        checkNear(usFm->stepHz, 200e3, 1.0, "US FM 200 kHz grid");
        checkNear(usFm->deemphasisUs, 75.0, 0.1, "US FM 75 us");
        checkNear(snapToBandGrid(*usFm, 88.15e6), 88.1e6, 1.0, "US FM snaps to odd 200 kHz channel");
    }

    const BandPlan* pmr = findBandPlan("eu-pmr");
    check(pmr && pmr->mode == DemodMode::NFM, "PMR446 band is NFM");
    const BandPlan* hf = findBandPlan("eu-hf");
    check(hf && hf->direct == DirectSampling::QBranch, "HF shortwave uses Q-branch");
    const BandPlan* mw = findBandPlan("eu-mw");
    const BandPlan* usMw = findBandPlan("us-mw");
    const BandPlan* lw = findBandPlan("eu-lw");
    const BandPlan* sw = findBandPlan("eu-sw");
    check(mw && mw->stepHz == 9e3 && mw->direct == DirectSampling::QBranch, "UK/EU medium wave uses 9 kHz and Q-branch");
    check(usMw && usMw->stepHz == 10e3 && usMw->direct == DirectSampling::QBranch, "US medium wave uses 10 kHz and Q-branch");
    check(lw && lw->direct == DirectSampling::QBranch, "long wave uses Q-branch");
    check(sw && sw->startHz <= 2.3e6 && sw->endHz >= 26.1e6, "shortwave plan covers the broadcast metre bands");
    const BandPlan* noaa = findBandPlan("us-noaa");
    check(noaa != nullptr, "NOAA band exists for US/NA");
    const BandPlan* frs = findBandPlan("us-frs");
    check(frs != nullptr, "FRS/GMRS band exists for US/NA");
    const BandPlan* ukCb = findBandPlan("eu-cb");
    check(ukCb && ukCb->mode == DemodMode::NFM, "UK CB is NFM");
    const BandPlan* usCb = findBandPlan("us-cb");
    check(usCb && usCb->mode == DemodMode::AM, "US CB is AM");

    check(bandPlansFor(Region::UkEu).size() >= 8, "UK/EU region lists its bands");
    check(bandPlansFor(Region::UsNa).size() >= 8, "US/NA region lists its bands");

    int pmrN = 0, frsN = 0, wxN = 0, marine = 0;
    bool guard = false, iss = false, ch16 = false;
    for (const auto& c : allStandardChannels()) {
        if (c.group == "PMR446") ++pmrN;
        if (c.group == "FRS/GMRS") ++frsN;
        if (c.group == "NOAA") ++wxN;
        if (c.group == "Marine VHF") ++marine;
        if (c.id == "air-guard") {
            guard = true;
            checkNear(c.frequencyHz, 121.5e6, 1.0, "airband guard frequency");
            check(c.mode == DemodMode::AM, "airband guard is AM");
        }
        if (c.id == "iss") {
            iss = true;
            checkNear(c.frequencyHz, 145.8e6, 1.0, "ISS downlink frequency");
        }
        if (c.label == "CH 16") {
            ch16 = true;
            checkNear(c.frequencyHz, 156.8e6, 1.0, "marine channel 16");
        }
    }
    check(pmrN == 16, "all 16 PMR446 channels");
    check(frsN == 22, "all 22 FRS/GMRS channels");
    check(wxN == 7, "all 7 NOAA channels");
    check(marine >= 7, "key marine channels present");
    check(guard && iss && ch16, "guard, ISS and marine 16 present");

    auto eu = standardChannelsFor(Region::UkEu);
    auto us = standardChannelsFor(Region::UsNa);
    bool euHasPmr = false, euHasFrs = false, usHasFrs = false, usHasPmr = false;
    for (const auto& c : eu) {
        if (c.group == "PMR446") euHasPmr = true;
        if (c.group == "FRS/GMRS") euHasFrs = true;
    }
    for (const auto& c : us) {
        if (c.group == "FRS/GMRS") usHasFrs = true;
        if (c.group == "PMR446") usHasPmr = true;
    }
    check(euHasPmr && !euHasFrs, "UK/EU directory includes PMR446 and hides FRS");
    check(usHasFrs && !usHasPmr, "US/NA directory includes FRS and hides PMR446");
}
