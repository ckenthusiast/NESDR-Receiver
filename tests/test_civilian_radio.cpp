#include "test_api.hpp"

#include "civilian/civilian_db.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>

void test_civilian_radio() {
    using namespace nesdr;
    const auto dir = std::filesystem::temp_directory_path() / "nesdr-civilian-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    CivilianRadioDb db;
#ifdef NESDR_CIVILIAN_DIR
    db.setBundledDir(NESDR_CIVILIAN_DIR);
#endif
    db.setUserDir(dir);
    const auto t0 = std::chrono::steady_clock::now();
    check(db.load(), "bundled civilian radio database loads");
    const auto t1 = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    check(ms < 150.0, "civilian radio database loads in under 150 ms");
    check(db.bundledBytes() > 0 && db.bundledBytes() < 5ull * 1024ull * 1024ull,
          "bundled civilian database stays under 5 MB");
    check(db.stations().size() >= 15000, "civilian database covers UK, Europe and US stations");

    CivilianFilter ukFm;
    ukFm.country = "UK";
    ukFm.band = "FM";
    ukFm.query = "BBC Radio 4 (FM)";
    auto uk = db.filter(ukFm);
    check(!uk.empty(), "UK FM search finds BBC Radio 4");

    CivilianFilter us;
    us.country = "US";
    us.band = "FM";
    check(db.filter(us).size() > 1000, "US FM filter returns licensed stations");

    CivilianFilter eu;
    eu.country = "Europe";
    eu.query = "France Inter";
    check(!db.filter(eu).empty(), "Europe filter finds curated French stations");

    CivilianFilter dab;
    dab.country = "UK";
    dab.band = "DAB";
    dab.query = "BBC Radio 4";
    auto dabRows = db.filter(dab);
    check(!dabRows.empty(), "UK DAB search finds BBC Radio 4");
    if (!dabRows.empty()) {
        const auto& s = db.stations()[static_cast<size_t>(dabRows.front())];
        check(s.dabBlock == "12B", "BBC Radio 4 DAB row is on block 12B");
        check(s.ensemble == "BBC National DAB", "BBC Radio 4 DAB row names the ensemble");
    }

    CivilianFilter lw;
    lw.country = "UK";
    lw.band = "AM";
    lw.query = "198";
    bool sawLw = false;
    for (int idx : db.filter(lw)) {
        const auto& s = db.stations()[static_cast<size_t>(idx)];
        if (s.band == "LW" && s.freqKhz == 198) sawLw = true;
    }
    check(sawLw, "AM/MW/LW filter includes BBC Radio 4 on 198 kHz");

    const auto mux = db.lookupEnsemble("CE15");
    check(mux.ensemble == "BBC National DAB", "EID CE15 cross-links to BBC National DAB");
    check(!mux.area.empty(), "ensemble lookup returns an area");

    CivilianFilter near;
    near.country = "UK";
    near.band = "FM";
    near.nearMe = true;
    near.lat = 51.5074;
    near.lon = -0.1278;
    near.radiusKm = 40.0;
    check(!db.filter(near).empty(), "Near Me finds UK FM stations around London");
    check(CivilianRadioDb::distanceKm(51.5074, -0.1278, 51.5074, -0.1278) < 0.01, "distance of a point to itself is zero");

    const auto custom = dir / "custom.csv";
    {
        std::ofstream out(custom);
        out << "country,region,station,band,freq_khz,dab_block,dab_eid,ensemble,rds_ps,site,lat,lon,source\n";
        out << "UK,Testville,Test FM,FM,101100,,,,TESTFM,Lab,51.5,-0.1,Import\n";
    }
    const auto imported = db.importFile(custom);
    check(imported.ok && imported.added == 1, "custom CSV import adds a station");
    CivilianFilter test;
    test.query = "Test FM";
    check(!db.filter(test).empty(), "imported station is searchable");
}
