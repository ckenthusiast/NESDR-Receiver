#pragma once

#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nesdr {

struct CivilianStation {
    std::string country;
    std::string region;
    std::string station;
    std::string band;  // FM, AM/MW, LW, DAB
    int freqKhz = 0;
    std::string dabBlock;
    std::string dabEid;
    std::string ensemble;
    std::string rdsPs;
    std::string site;
    double lat = 0.0;
    double lon = 0.0;
    bool hasCoord = false;
    std::string source;
};

struct CivilianFilter {
    std::string country = "All";  // All, UK, US, Europe, or a country name
    std::string band = "All";     // All, FM, AM, DAB
    std::string query;
    bool nearMe = false;
    double lat = 51.5074;
    double lon = -0.1278;
    double radiusKm = 80.0;
};

struct CivilianSyncStatus {
    bool running = false;
    bool ok = false;
    std::string message;
    int stationCount = 0;
};

struct CivilianImportResult {
    bool ok = false;
    int added = 0;
    std::string message;
};

struct DabMultiplexInfo {
    std::string eid;
    std::string ensemble;
    std::string area;
    std::string block;
};

class CivilianRadioDb {
public:
    CivilianRadioDb();
    ~CivilianRadioDb();

    CivilianRadioDb(const CivilianRadioDb&) = delete;
    CivilianRadioDb& operator=(const CivilianRadioDb&) = delete;

    void setBundledDir(std::filesystem::path dir);
    void setUserDir(std::filesystem::path dir);
    bool load();
    double lastLoadMs() const { return lastLoadMs_; }
    std::uintmax_t bundledBytes() const { return bundledBytes_; }

    const std::vector<CivilianStation>& stations() const { return stations_; }
    std::vector<int> filter(const CivilianFilter& filter) const;
    std::vector<std::string> countries() const;
    DabMultiplexInfo lookupEnsemble(const std::string& eid) const;

    CivilianImportResult importFile(const std::filesystem::path& path);

    void startSync();
    void pollSync();
    CivilianSyncStatus syncStatus() const;

    static std::filesystem::path findBundledDir();
    static std::filesystem::path defaultUserDir();
    static double distanceKm(double lat1, double lon1, double lat2, double lon2);
    static bool isEuropeCountry(const std::string& country);

private:
    bool loadNormalizedCsv(const std::filesystem::path& path, std::vector<CivilianStation>& out, bool append);
    bool loadJson(const std::filesystem::path& path, std::vector<CivilianStation>& out);
    void rebuildIndexes();
    void syncWorker();
    bool ingestSyncedSources();

    std::filesystem::path bundledDir_;
    std::filesystem::path userDir_;
    std::vector<CivilianStation> stations_;
    std::vector<CivilianStation> imported_;
    double lastLoadMs_ = 0.0;
    std::uintmax_t bundledBytes_ = 0;

    mutable std::mutex mu_;
    std::thread syncThread_;
    std::atomic<bool> syncRunning_{false};
    std::atomic<bool> syncDone_{false};
    CivilianSyncStatus syncStatus_;
    std::string syncError_;
};

}  // namespace nesdr
