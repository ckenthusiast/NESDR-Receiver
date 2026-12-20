#include "test_api.hpp"

#include "record/audio_recorder.hpp"
#include "util/recording_name.hpp"
#include "util/session_settings.hpp"

#include <filesystem>
#include <fstream>

void test_session() {
    using namespace nesdr;
    check(sanitizeStationName("SIM FM 1!") == "SIM_FM_1", "station name sanitised");
    const std::string base = recordingBaseName(100.2e6, DemodMode::WFM, "SIM FM 1");
    check(base.find("100.200MHz") != std::string::npos, "recording name includes frequency");
    check(base.find("_WFM_") != std::string::npos, "recording name includes mode");
    check(base.find("SIM_FM_1") != std::string::npos, "recording name includes station");
    check(base.size() > 20 && base[4] == '-' && base[10] == '_', "recording name starts with date and time");

    const auto dir = std::filesystem::temp_directory_path() / "nesdr_session_test";
    std::filesystem::create_directories(dir);
    const auto cfg = dir / "config.json";
    SessionSettings s;
    s.frequencyHz = 101.1e6;
    s.mode = DemodMode::NFM;
    s.bandwidthHz = 12500;
    s.volume = 0.4f;
    s.squelchDb = -48.0f;
    s.region = Region::UsNa;
    s.bandId = "us-fm";
    s.sidebarTab = 1;
    s.drawerOpen = false;
    s.gainDb = 28.0f;
    s.ppm = 1;
    s.sampleRate = 2.048e6;
    s.directSampling = DirectSampling::QBranch;
    s.lockouts = {100.4e6, 99.5e6};
    s.recordingsPath = (dir / "recs").string();
    s.windowW = 1440;
    s.windowH = 900;
    check(saveSession(cfg, s), "session config saved");

    SessionSettings loaded;
    check(loadSession(cfg, loaded), "session config loaded");
    checkNear(loaded.frequencyHz, 101.1e6, 1.0, "session frequency restored");
    check(loaded.mode == DemodMode::NFM, "session mode restored");
    check(loaded.region == Region::UsNa, "session region restored");
    check(loaded.bandId == "us-fm", "session band restored");
    check(loaded.sidebarTab == 1, "session sidebar tab restored");
    check(!loaded.drawerOpen, "session drawer state restored");
    check(loaded.lockouts.size() == 2, "session lockouts restored");
    check(loaded.directSampling == DirectSampling::QBranch, "session direct sampling restored");
    check(loaded.windowW == 1440 && loaded.windowH == 900, "session window size restored");

    AudioRecorder rec;
    const auto wav = dir / (base + ".wav");
    check(rec.startNamed(wav), "named WAV recording starts");
    float silence[64] = {};
    rec.push(silence, 64, true);
    rec.stop();
    check(std::filesystem::exists(wav), "auto-named recording file exists");
}
