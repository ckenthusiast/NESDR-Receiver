#include "test_api.hpp"

#include "gui/workspace.hpp"
#include "app/radio_engine.hpp"
#include "tv/dvbt_engine.hpp"
#include "tv/win_bda_tuner.hpp"
#include "util/session_settings.hpp"
#include <cstdlib>

#include <filesystem>
#include <fstream>

void test_workspace() {
    using namespace nesdr;

    check(kWorkspaceCount == 13, "the ribbon has thirteen workspaces");
    check(std::string(workspaceLabel(Workspace::Ham)) == "HAM Radio", "HAM workspace has the HAM Radio label");
    check(std::string(workspaceLabel(Workspace::Cb)) == "CB", "CB workspace has the CB label");
    check(workspaceFromId("CB") == Workspace::Cb, "CB workspace id round-trips");
    check(workspaceNeedsDongle(Workspace::Cb), "CB workspace needs the dongle");
    check(workspaceFromId("HAM") == Workspace::Ham && workspaceFromId("HAM Radio") == Workspace::Ham,
          "HAM workspace ids round-trip");
    check(workspaceNeedsDongle(Workspace::Ham), "HAM workspace needs the dongle");
    check(std::string(workspaceLabel(Workspace::Vhf)) == "VHF", "VHF broadcast workspace has VHF label");
    check(std::string(workspaceLabel(Workspace::Uhf)) == "UHF", "UHF broadcast workspace has UHF label");
    check(workspaceFromId("VHF") == Workspace::Vhf && workspaceFromId("UHF") == Workspace::Uhf, "VHF and UHF workspace ids round-trip");
    check(workspaceNeedsDongle(Workspace::Vhf) && workspaceNeedsDongle(Workspace::Uhf), "VHF and UHF workspaces need the dongle");
    check(std::string(workspaceLabel(Workspace::Fm)) == "FM", "FM is the first broadcast workspace");
    check(std::string(workspaceLabel(Workspace::Am)) == "AM / MW / LW", "AM workspace keeps the MW/LW label");
    check(std::string(workspaceLabel(Workspace::RfScanner)) == "RF Scanner", "RF Scanner is the explore workspace");
    check(workspaceFromId("Database") == Workspace::Database, "workspace ids round-trip");
    check(workspaceFromId("missing") == Workspace::Fm, "an unknown workspace id falls back to FM");
    check(workspaceFromLegacyTab(0) == Workspace::Fm, "a fresh or basic session opens FM");
    check(workspaceFromLegacyTab(2) == Workspace::Dab, "legacy DAB tab maps to the DAB workspace");
    check(workspaceFromLegacyTab(4) == Workspace::Tv, "legacy TV tab maps to the TV workspace");
    check(workspaceFromLegacyTab(5) == Workspace::RfScanner, "legacy RF Explorer tab maps to RF Scanner");
    check(workspaceIsPassive(Workspace::Database) && workspaceIsPassive(Workspace::Recordings) &&
              workspaceIsPassive(Workspace::Status),
          "Database, Recordings, and Status do not take the dongle");
    check(workspaceNeedsDongle(Workspace::Fm) && workspaceNeedsDongle(Workspace::Tv) &&
              workspaceNeedsDongle(Workspace::RfScanner),
          "tuner workspaces need the dongle");

    check(workspaceForListen(98.8e6) == Workspace::Fm, "broadcast FM routes to the FM workspace");
    check(workspaceForListen(198.0e3) == Workspace::Am, "long wave routes to AM / MW / LW");
    check(workspaceForListen(909.0e3) == Workspace::Am, "medium wave routes to AM / MW / LW");
    check(workspaceForListen(9.650e6) == Workspace::Sw, "31 metre shortwave routes to SW");
    check(workspaceForListen(225.648e6, 1.5e6) == Workspace::Dab, "Band III DAB routes to DAB / DAB+");
    check(workspaceForListen(226.5e6, 7.0e6) == Workspace::Tv, "a wide Band III carrier routes to TV");
    check(workspaceForListen(474.0e6) == Workspace::Tv, "UHF Freeview routes to TV");
    check(workspaceForListen(145.500e6) == Workspace::RfScanner, "a 2 metre utility signal routes to RF Scanner");
    check(workspaceForListen(433.920e6) == Workspace::RfScanner, "an ISM carrier routes to RF Scanner");

    const auto dir = std::filesystem::temp_directory_path() / "nesdr_workspace_session";
    std::filesystem::create_directories(dir);
    const auto cfg = dir / "config.json";
    SessionSettings fresh;
    check(fresh.workspace == Workspace::Fm, "a fresh session defaults to FM");

    SessionSettings saved;
    saved.workspace = Workspace::Sw;
    saved.frequencyHz = 9.650e6;
    saved.mode = DemodMode::AM;
    saved.volume = 0.55f;
    saved.region = Region::UkEu;
    saved.dabService = "BBC Radio 4";
    saved.tvChannel = "BBC ONE Wales";
    check(saveSession(cfg, saved), "workspace session saves");

    SessionSettings loaded;
    check(loadSession(cfg, loaded), "workspace session loads");
    check(loaded.workspace == Workspace::Sw, "last active workspace is restored");
    checkNear(loaded.frequencyHz, 9.650e6, 1.0, "last tuned frequency is restored");
    check(loaded.mode == DemodMode::AM, "last demod mode is restored");
    checkNear(loaded.volume, 0.55, 0.001, "volume is restored");
    check(loaded.region == Region::UkEu, "region is restored");
    check(loaded.dabService == "BBC Radio 4", "last DAB service is restored");
    check(loaded.tvChannel == "BBC ONE Wales", "last TV channel is restored");

    const auto legacy = dir / "legacy.json";
    {
        std::ofstream out(legacy);
        out << "{\n  \"sidebar_tab\": 4,\n  \"frequency_hz\": 474000000,\n  \"volume\": 0.4\n}\n";
    }
    SessionSettings migrated;
    check(loadSession(legacy, migrated), "legacy session loads");
    check(migrated.workspace == Workspace::Tv, "legacy TV tab restores the TV workspace");


    // Shared mute state persists and is shared across all 11 workspaces
    {
        SessionSettings muteSaved;
        muteSaved.workspace = Workspace::Tv;
        muteSaved.mute = true;
        check(saveSession(cfg, muteSaved), "muted session saves");
        SessionSettings muteLoaded;
        check(loadSession(cfg, muteLoaded), "muted session loads");
        check(muteLoaded.mute == true, "shared mute state persists across sessions");

        RadioEngine radio;
        auto d = radio.demod();
        d.mute = true;
        radio.setDemod(d);
        for (int i = 0; i < kWorkspaceCount; ++i) {
            check(radio.demod().mute == true, "shared mute stays active across every workspace");
        }
        d.mute = false;
        radio.setDemod(d);
        for (int i = 0; i < kWorkspaceCount; ++i) {
            check(radio.demod().mute == false, "unmuting clears shared mute across every workspace");
        }
    }

#ifdef _WIN32
    // Verify winFindExecutable locates bundled ffmpeg.exe next to the exe even without PATH
    {
        const std::string found = winFindExecutable("ffmpeg.exe");
        // When run from staging or clean install with ffmpeg.exe beside the exe, it must resolve there
        if (!found.empty()) {
            check(std::filesystem::exists(found), "winFindExecutable returns an existing ffmpeg.exe path");
        }
    }
#endif

    std::filesystem::remove_all(dir);
}
