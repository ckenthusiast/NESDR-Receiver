#include "test_api.hpp"

#include "gui/workspace.hpp"
#include "radio/band_plan.hpp"
#include "radio/cb_channels.hpp"
#include "util/session_settings.hpp"

#include <filesystem>
#include <string>

void test_cb() {
    using namespace nesdr;

    check(std::string(workspaceLabel(Workspace::Cb)) == "CB", "CB workspace has the CB label");
    check(workspaceFromId("CB") == Workspace::Cb, "CB workspace id round-trips");
    check(workspaceNeedsDongle(Workspace::Cb), "CB workspace needs the dongle");
    check(workspaceFromId("HAM") == Workspace::Ham, "HAM remains a separate workspace from CB");
    check(kWorkspaceCount == 13, "the ribbon has thirteen workspaces including CB");

    const auto cept = cbChannels(CbPlan::Cept);
    const auto uk81 = cbChannels(CbPlan::Uk81);
    check(cept.size() == 40, "CEPT / EU / US CB lists channels 1 to 40");
    check(uk81.size() == 40, "UK 27/81 CB lists channels 1 to 40");
    checkNear(cept.front().frequencyHz, 26.965e6, 1.0, "CEPT channel 1 is 26.965 MHz");
    checkNear(cept.back().frequencyHz, 27.405e6, 1.0, "CEPT channel 40 is 27.405 MHz");
    checkNear(uk81.front().frequencyHz, 27.60125e6, 1.0, "UK 27/81 channel 1 is 27.60125 MHz");
    checkNear(uk81.back().frequencyHz, 27.99125e6, 1.0, "UK 27/81 channel 40 is 27.99125 MHz");

    const CbChannel* ch9 = findCbChannel(cept, 9);
    const CbChannel* ch19 = findCbChannel(cept, 19);
    const CbChannel* ch23 = findCbChannel(cept, 23);
    const CbChannel* ch24 = findCbChannel(cept, 24);
    const CbChannel* ch25 = findCbChannel(cept, 25);
    check(ch9 && ch9->note == "Emergency", "channel 9 is marked as the emergency channel");
    check(ch19 && ch19->note == "Highway", "channel 19 is marked as the highway channel");
    checkNear(ch9 ? ch9->frequencyHz : 0.0, 27.065e6, 1.0, "CEPT channel 9 is 27.065 MHz");
    checkNear(ch19 ? ch19->frequencyHz : 0.0, 27.185e6, 1.0, "CEPT channel 19 is 27.185 MHz");
    checkNear(ch23 ? ch23->frequencyHz : 0.0, 27.255e6, 1.0, "CEPT channel 23 is 27.255 MHz");
    checkNear(ch24 ? ch24->frequencyHz : 0.0, 27.235e6, 1.0, "CEPT channel 24 is 27.235 MHz");
    checkNear(ch25 ? ch25->frequencyHz : 0.0, 27.245e6, 1.0, "CEPT channel 25 is 27.245 MHz");

    const auto euPlans = cbPlansFor(Region::UkEu);
    const auto usPlans = cbPlansFor(Region::UsNa);
    check(euPlans.size() == 2, "UK/EU CB dashboard offers CEPT and UK 27/81");
    check(usPlans.size() == 1 && usPlans.front() == CbPlan::Cept, "US/NA CB dashboard uses the 40-channel plan");
    check(defaultCbMode(Region::UkEu) == DemodMode::NFM, "UK/EU CB defaults to FM");
    check(defaultCbMode(Region::UsNa) == DemodMode::AM, "US/NA CB defaults to AM");
    check(cbModeAllowed(DemodMode::AM) && cbModeAllowed(DemodMode::NFM) && cbModeAllowed(DemodMode::USB) &&
              cbModeAllowed(DemodMode::LSB),
          "CB receive modes include AM, FM, USB and LSB");
    check(std::string(cbModeLabel(DemodMode::NFM)) == "FM", "CB FM is shown as FM");
    check(cbChannelForFrequency(cept, 27.185e6) && cbChannelForFrequency(cept, 27.185e6)->number == 19,
          "27.185 MHz maps to CEPT channel 19");

    const BandPlan* ukCb = findBandPlan("eu-cb");
    const BandPlan* usCb = findBandPlan("us-cb");
    check(ukCb && ukCb->startHz == 27.60125e6 && ukCb->endHz == 27.99125e6, "existing UK CB broadcast band is unchanged");
    check(ukCb && ukCb->mode == DemodMode::NFM, "existing UK CB broadcast band stays NFM");
    check(usCb && usCb->startHz == 26.965e6 && usCb->endHz == 27.405e6, "existing US CB broadcast band is unchanged");
    check(usCb && usCb->mode == DemodMode::AM, "existing US CB broadcast band stays AM");
    check(workspaceForListen(27.185e6) == Workspace::RfScanner, "CB listen routing stays on the existing path");
    check(workspaceForListen(9.650e6) == Workspace::Sw, "shortwave listen routing stays on SW");
    check(workspaceForListen(145.500e6) == Workspace::RfScanner, "2 metre listen routing stays on RF Scanner");

    const auto dir = std::filesystem::temp_directory_path() / "nesdr_cb_session";
    std::filesystem::create_directories(dir);
    const auto cfg = dir / "config.json";
    SessionSettings saved;
    saved.workspace = Workspace::Cb;
    saved.frequencyHz = 27.185e6;
    saved.mode = DemodMode::NFM;
    saved.bandwidthHz = 10000.0f;
    saved.squelchEnabled = true;
    saved.cbPlan = "cept";
    saved.cbChannel = 19;
    saved.cbMode = DemodMode::NFM;
    saved.cbBandwidthHz = 10000.0f;
    check(saveSession(cfg, saved), "CB session saves");
    SessionSettings loaded;
    check(loadSession(cfg, loaded), "CB session loads");
    check(loaded.workspace == Workspace::Cb, "last CB workspace is restored");
    checkNear(loaded.frequencyHz, 27.185e6, 1.0, "last CB frequency is restored");
    check(loaded.mode == DemodMode::NFM, "last CB mode is restored");
    check(loaded.cbPlan == "cept", "last CB plan is restored");
    check(loaded.cbChannel == 19, "last CB channel is restored");
    check(loaded.cbMode == DemodMode::NFM, "last CB mode is restored");
    checkNear(loaded.cbBandwidthHz, 10000.0, 0.1, "last CB bandwidth is restored");
    std::filesystem::remove_all(dir);
}
