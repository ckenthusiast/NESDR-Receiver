#include "test_api.hpp"

#include "scanner/band_presets.hpp"
#include "scanner/scanner.hpp"

#include <cmath>

void test_scanner() {
    using namespace nesdr;
    check(bandPresets().size() >= 8, "band presets include required bands");
    bool fm = false, air = false, hf = false;
    for (const auto& p : bandPresets()) {
        if (p.name.find("FM Broadcast") != std::string::npos) fm = true;
        if (p.name.find("Airband") != std::string::npos) air = true;
        if (p.name.find("HF Shortwave") != std::string::npos) {
            hf = true;
            check(p.direct == DirectSampling::QBranch, "HF preset uses Q-branch");
        }
    }
    check(fm && air && hf, "required band presets present");

    ScannerConfig cfg;
    cfg.startHz = 100.0e6;
    cfg.endHz = 100.3e6;
    cfg.stepHz = 100.0e3;
    cfg.snrThresholdDb = 10.0f;
    cfg.dwellSec = 0.1;
    cfg.pauseOnActivity = false;
    cfg.mode = DemodMode::WFM;

    std::vector<double> freqs = {100.0e6, 100.1e6, 100.2e6, 100.3e6};
    std::vector<float> pwr = {-80.0f, -40.0f, -82.0f, -35.0f};
    auto found = Scanner::searchSweep(cfg, freqs, pwr, -80.0f);
    check(found.size() == 2, "search finds two strong channels");

    Scanner sc;
    sc.configure(cfg);
    sc.addLockout(100.1e6);
    check(sc.isLockedOut(100.1e6), "lockout stored");
    sc.start();
    double t = 0.0;
    bool sawStrong = false;
    for (int i = 0; i < 80; ++i) {
        t += 0.06;
        const double hz = sc.currentFrequency();
        float power = -80.0f;
        if (std::abs(hz - 100.1e6) < 1.0) power = -40.0f;
        if (std::abs(hz - 100.3e6) < 1.0) power = -35.0f;
        sc.tick(t, power, -80.0f);
        if (std::abs(sc.currentFrequency() - 100.1e6) < 1.0) {
            sawStrong = true;
        }
    }
    check(!sawStrong, "scanner skips lockout frequency");
    bool discovered303 = false;
    for (const auto& d : sc.discovered()) {
        if (std::abs(d.frequencyHz - 100.3e6) < 1.0) discovered303 = true;
        check(std::abs(d.frequencyHz - 100.1e6) > 1.0, "locked-out channel not discovered");
    }
    check(discovered303, "scanner discovers unlocked active channel");

    sc.stop();
    check(!sc.running(), "scanner stops");
}
