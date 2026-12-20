#pragma once

#include "radio/band_plan.hpp"
#include "scanner/scan_history.hpp"

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nesdr {

enum class FreqLayer {
    User,
    Spot,
    Imported,
    Eibi,
    Allocation
};

struct FreqEntry {
    std::string id;
    FreqLayer layer = FreqLayer::Allocation;
    std::string label;
    std::string category;
    std::string region;
    std::string description;
    std::string notes;
    std::string recommendedMode;
    float recommendedBandwidthHz = 0.0f;
    std::string recommendedDecoder;
    double frequencyHz = 0.0;
    double startHz = 0.0;
    double endHz = 0.0;
    double toleranceHz = 2500.0;
    bool range = false;
    bool onAirNow = false;
    std::string schedule;
    std::string days;
    std::string itu;
    std::string language;
    std::string target;
};

struct FreqLookup {
    double frequencyHz = 0.0;
    std::vector<FreqEntry> matches;

    const FreqEntry* best() const { return matches.empty() ? nullptr : &matches.front(); }
    bool onAirNow() const;
    std::string headline() const;
    std::string explanation() const;
};

struct EibiSyncStatus {
    bool running = false;
    bool ok = false;
    std::string message;
    std::string sourceUrl;
    int stationCount = 0;
};

struct ImportResult {
    bool ok = false;
    int added = 0;
    std::string message;
};

class FrequencyDatabase {
public:
    FrequencyDatabase();
    ~FrequencyDatabase();

    FrequencyDatabase(const FrequencyDatabase&) = delete;
    FrequencyDatabase& operator=(const FrequencyDatabase&) = delete;

    void setBundledDir(std::filesystem::path dir);
    void setUserDir(std::filesystem::path dir);
    bool load();

    const std::filesystem::path& bundledDir() const { return bundledDir_; }
    const std::filesystem::path& userDir() const { return userDir_; }
    std::filesystem::path userLabelsPath() const;
    std::filesystem::path eibiCachePath() const;
    std::filesystem::path importedPath() const;

    FreqLookup lookup(double hz, Region region) const;
    FreqLookup lookupAt(double hz, Region region, int utcHhmm, int weekdaySun0) const;

    std::vector<FreqEntry> allocations() const;
    std::vector<FreqEntry> spots() const;
    std::vector<FreqEntry> eibiStations() const;
    std::vector<FreqEntry> userLabels() const;
    std::vector<FreqEntry> imported() const;
    std::vector<FreqEntry> browserRows(Region region, bool onAirOnly) const;

    bool upsertUserLabel(FreqEntry entry);
    bool removeUserLabel(const std::string& id);
    bool saveUserLabels() const;

    ImportResult importFile(const std::filesystem::path& path);
    bool loadEibiText(const std::string& text, bool replaceExisting);
    bool loadEibiFile(const std::filesystem::path& path, bool replaceExisting);

    void startEibiSync();
    void pollEibiSync();
    EibiSyncStatus eibiStatus() const;

    void enrich(ScanSignal& signal, Region region) const;

    static std::filesystem::path findBundledDir();
    static std::filesystem::path defaultUserDir();
    static bool regionVisible(const std::string& entryRegion, Region active);
    static bool eibiOnAir(const std::string& timeUtc, const std::string& days, int utcHhmm, int weekdaySun0);
    static std::string latin1ToUtf8(const std::string& raw);
    static int utcHhmmNow();
    static int utcWeekdaySun0Now();

private:
    bool loadAllocations(const std::filesystem::path& path);
    bool loadSpots(const std::filesystem::path& path);
    bool loadUserLabels();
    bool loadImported();
    bool saveImported() const;
    void syncWorker();
    static std::string discoverEibiCsvUrl(std::string& error);
    static std::string fallbackSeasonCsv();

    std::filesystem::path bundledDir_;
    std::filesystem::path userDir_;
    std::vector<FreqEntry> allocations_;
    std::vector<FreqEntry> spots_;
    std::vector<FreqEntry> eibi_;
    std::vector<FreqEntry> users_;
    std::vector<FreqEntry> imported_;

    mutable std::mutex mu_;
    std::thread syncThread_;
    std::atomic<bool> syncRunning_{false};
    std::atomic<bool> syncDone_{false};
    std::string syncBody_;
    std::string syncError_;
    std::string syncUrl_;
    EibiSyncStatus syncStatus_;
};

std::string freqLayerName(FreqLayer layer);
void enrichScanSignal(ScanSignal& signal, const FrequencyDatabase& db, Region region);

}  // namespace nesdr
