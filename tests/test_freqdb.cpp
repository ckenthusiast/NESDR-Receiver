#include "test_api.hpp"

#include "freqdb/freq_db.hpp"
#include "scanner/scan_history.hpp"

#include <filesystem>
#include <fstream>
#include <string>

namespace {

void loadDb(nesdr::FrequencyDatabase& db, const std::filesystem::path& userDir) {
#ifdef NESDR_FREQDB_DIR
    db.setBundledDir(NESDR_FREQDB_DIR);
#endif
    db.setUserDir(userDir);
    db.load();
}

bool hasLabel(const nesdr::FreqLookup& hit, const std::string& needle) {
    for (const auto& m : hit.matches) {
        if (m.label.find(needle) != std::string::npos) return true;
    }
    return false;
}

}  // namespace

void test_freqdb() {
    using namespace nesdr;
    const auto dir = std::filesystem::temp_directory_path() / "nesdr-freqdb-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    FrequencyDatabase db;
    loadDb(db, dir);
    check(db.allocations().size() >= 40, "bundled allocations cover the NESDR range");
    check(db.spots().size() >= 100, "bundled spot list has at least 100 frequencies");
    check(!db.eibiStations().empty(), "EiBi starter schedule loads");

    const auto fm = db.lookupAt(100.2e6, Region::UkEu, 1200, 1);
    check(hasLabel(fm, "FM Broadcast") || hasLabel(fm, "SIM FM"), "FM broadcast allocation or spot matches 100.2 MHz");

    const auto aprsEu = db.lookupAt(144.800e6, Region::UkEu, 1200, 1);
    check(aprsEu.best() != nullptr, "144.800 MHz has a best match");
    check(aprsEu.best() && aprsEu.best()->label.find("APRS") != std::string::npos, "APRS Europe spot matches with tolerance");
    check(aprsEu.best() && aprsEu.best()->recommendedMode == "NFM", "APRS spot recommends NFM");
    check(aprsEu.best() && aprsEu.best()->recommendedDecoder == "APRS", "APRS spot recommends the APRS decoder");

    const auto near = db.lookupAt(144.8015e6, Region::UkEu, 1200, 1);
    check(hasLabel(near, "APRS"), "spot matching accepts a small frequency tolerance");
    const auto far = db.lookupAt(144.820e6, Region::UkEu, 1200, 1);
    check(!hasLabel(far, "APRS Europe"), "spot matching rejects a frequency outside tolerance");

    const auto pmrUk = db.lookupAt(446.00625e6, Region::UkEu, 1200, 1);
    check(hasLabel(pmrUk, "PMR446"), "PMR446 is visible in the UK/EU region");
    const auto pmrUs = db.lookupAt(446.00625e6, Region::UsNa, 1200, 1);
    check(!hasLabel(pmrUs, "PMR446"), "PMR446 is hidden in the US/NA region");
    const auto frsUs = db.lookupAt(462.5625e6, Region::UsNa, 1200, 1);
    check(hasLabel(frsUs, "FRS"), "FRS/GMRS is visible in the US/NA region");
    const auto frsUk = db.lookupAt(462.5625e6, Region::UkEu, 1200, 1);
    check(!hasLabel(frsUk, "FRS"), "FRS/GMRS is hidden in the UK/EU region");
    const auto adsb = db.lookupAt(1090.0e6, Region::All, 1200, 1);
    check(hasLabel(adsb, "ADS-B"), "ADS-B allocation matches L-band");
    const auto hyd = db.lookupAt(1420.405e6, Region::UkEu, 1200, 1);
    check(hasLabel(hyd, "Hydrogen"), "hydrogen line spot matches");
    const auto hf = db.lookupAt(7.100e6, Region::UkEu, 1200, 1);
    check(hasLabel(hf, "40m"), "40 m amateur allocation matches HF");
    const auto uhf = db.lookupAt(433.920e6, Region::UkEu, 1200, 1);
    check(hasLabel(uhf, "433"), "433 MHz ISM spot or allocation matches UHF");

    const std::string sample =
        "freq_khz;time_utc;days;itu;station;lng;target;remarks\n"
        "5900;0600-1700;;HOL;Radio Horizon;NL;Eu;\n"
        "963;2200-0200;;TUN;Radio Tunis Chaine Int.;F;TUN;\n"
        "6070;0000-2400;Mo-Fr;CAN;Test Day Station;E;NAm;\n";
    check(db.loadEibiText(sample, true), "EiBi CSV parser accepts the open schedule format");
    check(FrequencyDatabase::eibiOnAir("0600-1700", "", 1200, 1), "daytime EiBi window is on air at 1200 UTC");
    check(!FrequencyDatabase::eibiOnAir("0600-1700", "", 1800, 1), "daytime EiBi window is off air at 1800 UTC");
    check(FrequencyDatabase::eibiOnAir("2200-0200", "", 2300, 1), "midnight wrap is on air at 2300 UTC");
    check(FrequencyDatabase::eibiOnAir("2200-0200", "", 100, 1), "midnight wrap is on air at 0100 UTC");
    check(!FrequencyDatabase::eibiOnAir("2200-0200", "", 300, 1), "midnight wrap is off air at 0300 UTC");
    check(FrequencyDatabase::eibiOnAir("0000-2400", "Mo-Fr", 1200, 1), "weekday schedule matches Monday");
    check(!FrequencyDatabase::eibiOnAir("0000-2400", "Mo-Fr", 1200, 0), "weekday schedule skips Sunday");

    const auto live = db.lookupAt(963.0e3, Region::UkEu, 2300, 1);
    bool sawOnAir = false;
    for (const auto& m : live.matches) {
        if (m.layer == FreqLayer::Eibi && m.label.find("Tunis") != std::string::npos && m.onAirNow) sawOnAir = true;
    }
    check(sawOnAir, "EiBi lookup flags a midnight-wrap station as ON AIR NOW");
    const auto dark = db.lookupAt(963.0e3, Region::UkEu, 300, 1);
    bool stillOn = false;
    for (const auto& m : dark.matches) {
        if (m.layer == FreqLayer::Eibi && m.label.find("Tunis") != std::string::npos && m.onAirNow) stillOn = true;
    }
    check(!stillOn, "EiBi lookup clears ON AIR NOW outside the wrap window");

    FreqEntry custom;
    custom.frequencyHz = 144.800e6;
    custom.label = "My shack APRS";
    custom.category = "Amateur";
    custom.description = "Personal note for the local APRS digipeater.";
    custom.notes = "roof antenna";
    custom.region = "Global";
    custom.toleranceHz = 3000.0;
    check(db.upsertUserLabel(custom), "custom label saves to user_labels.json");
    const auto overridden = db.lookupAt(144.800e6, Region::UkEu, 1200, 1);
    check(overridden.best() && overridden.best()->layer == FreqLayer::User, "user label wins lookup priority");
    check(overridden.best() && overridden.best()->label == "My shack APRS", "user label replaces the bundled spot name");

    FrequencyDatabase again;
#ifdef NESDR_FREQDB_DIR
    again.setBundledDir(NESDR_FREQDB_DIR);
#endif
    again.setUserDir(dir);
    check(again.load(), "frequency database reloads bundled data and user labels");
    const auto round = again.lookupAt(144.800e6, Region::UkEu, 1200, 1);
    check(round.best() && round.best()->label == "My shack APRS", "user label JSON round-trip restores the custom name");
    check(round.best() && round.best()->description.find("digipeater") != std::string::npos,
          "user label JSON round-trip restores the explanation");

    const auto csvPath = dir / "extra.csv";
    {
        std::ofstream out(csvPath);
        out << "freq_mhz,label,category,mode,description\n";
        out << "145.500,Club calling,Amateur,NFM,Local club simplex channel.\n";
    }
    const auto imported = again.importFile(csvPath);
    check(imported.ok && imported.added == 1, "generic CSV frequency list imports");
    const auto club = again.lookupAt(145.500e6, Region::UkEu, 1200, 1);
    check(hasLabel(club, "Club calling"), "imported CSV label is searchable");

    ScanSignal hit;
    hit.frequencyHz = 121.500e6;
    hit.mode = DemodMode::AM;
    hit.bandName = "Airband";
    enrichScanSignal(hit, again, Region::UkEu);
    check(hit.dbLabel.find("Guard") != std::string::npos || hit.dbLabel.find("121.5") != std::string::npos,
          "scan history auto-labelling names airband guard");
    check(!hit.dbDescription.empty(), "scan history auto-labelling stores the plain-English explanation");

    const auto scanDir = dir / "scans";
    ScanHistoryStore store(scanDir);
    auto session = store.beginSession("Demo", "UK / EU");
    store.record(session, hit);
    check(!store.master().empty() && !store.master().front().dbLabel.empty(),
          "scan history persists the database label");
}
