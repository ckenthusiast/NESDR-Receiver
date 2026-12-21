#pragma once

#include "bookmarks/bookmark_store.hpp"
#include "civilian/civilian_db.hpp"
#include "freqdb/freq_db.hpp"
#include "radio/band_plan.hpp"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace nesdr {

struct RfDetection {
    double peakHz = 0.0;
    double centroidHz = 0.0;
    double bandwidthHz = 0.0;
    float peakSnrDb = 0.0f;
    float avgSnrDb = 0.0f;
    float noiseFloorDb = -120.0f;
    std::string shape;
};

struct RfExplorerSignal {
    std::string id;
    double peakHz = 0.0;
    double centroidHz = 0.0;
    double bandwidthKhz = 0.0;
    double maxBandwidthKhz = 0.0;
    float peakSnrDb = 0.0f;
    float avgSnrDb = 0.0f;
    float noiseFloorDb = -120.0f;
    std::string shape;
    int hitCount = 0;
    int sweepsSeen = 0;
    int totalSweepsAtFreq = 0;
    float dutyCyclePct = 0.0f;
    int64_t firstSeenUtc = 0;
    int64_t lastSeenUtc = 0;
    int firstSweep = 0;
    std::vector<float> recentSnrHistory;
    bool known = false;
    bool starred = false;
    bool interestingDismissed = false;
    bool userMarkedKnown = false;
    bool userMarkedUnknown = false;
    bool seenThisSweep = false;
    std::string name;
    std::string service;
    std::string bandExplanation;
    std::string notes;
    std::string matchKind;
    std::string interestingReason;
    std::string recommendedMode = "NFM";
    float recommendedBandwidthHz = 12500.0f;
};

struct RfSpectrumOverview {
    double startHz = 24.0e6;
    double endHz = 1766.0e6;
    std::vector<float> maxHoldDb;
    std::vector<float> averageDb;
    int sweeps = 0;
};

enum class RfListKind { Interesting, Unknown, Known, All };

enum class RfSortKey { Frequency, PeakSnr, Hits, DutyCycle, Bandwidth, LastSeen };

struct RfListFilter {
    std::string query;
    float minSnrDb = -200.0f;
    int minHits = 0;
    double minBandwidthKhz = 0.0;
    double maxBandwidthKhz = 0.0;
    RfSortKey sort = RfSortKey::Frequency;
    bool descending = false;
};

class RfExplorerDatabase {
public:
    static constexpr int kHistoryLimit = 32;
    static constexpr double kMergeToleranceHz = 12500.0;

    void setPath(std::filesystem::path path);
    const std::filesystem::path& path() const { return path_; }

    void setCatalog(const FrequencyDatabase* freqDb, Region region, std::vector<Bookmark> bookmarks,
                    std::vector<CivilianStation> stations);

    void observe(const RfDetection& detection, int sweepIndex, int64_t nowUtc);
    void finishSweep(int sweepIndex, double startHz, double endHz, int64_t nowUtc);
    void configureOverview(double startHz, double endHz, int bins);
    void accumulateOverview(double hz, float db);
    void finishOverviewSweep();

    bool load();
    bool saveAtomic() const;
    bool exportJson(const std::filesystem::path& path) const;
    bool exportCsv(const std::filesystem::path& path) const;
    void clear();

    void setSessionNotes(std::string notes);
    std::string sessionNotes() const;
    int sweepCount() const;
    void setSweepCount(int count);

    std::vector<RfExplorerSignal> signals() const;
    RfSpectrumOverview overview() const;
    bool signalById(const std::string& id, RfExplorerSignal& out) const;

    void star(const std::string& id, bool on);
    void dismissInteresting(const std::string& id, bool dismissed);
    void markKnown(const std::string& id, const std::string& name, const std::string& notes);
    void markUnknown(const std::string& id);
    void setNotes(const std::string& id, const std::string& notes);

    std::vector<RfExplorerSignal> query(RfListKind kind, const RfListFilter& filter) const;
    int count(RfListKind kind) const;

    static bool overlaps(const RfExplorerSignal& signal, const RfDetection& detection);
    static void refreshInteresting(RfExplorerSignal& signal, int currentSweep);
    static std::string csvEscape(const std::string& text);
    static bool isInteresting(const RfExplorerSignal& signal);

private:
    void classifyLocked(RfExplorerSignal& signal) const;
    void reclassifyAllLocked();
    bool writeJsonFile(const std::filesystem::path& path) const;
    RfExplorerSignal* findLocked(const std::string& id);

    std::filesystem::path path_;
    mutable std::mutex mu_;
    std::vector<RfExplorerSignal> signals_;
    RfSpectrumOverview overview_{};
    std::string sessionNotes_;
    int sweepCount_ = 0;
    const FrequencyDatabase* freqDb_ = nullptr;
    Region region_ = Region::UkEu;
    std::vector<Bookmark> bookmarks_;
    std::vector<CivilianStation> stations_;
    std::vector<double> overviewSum_;
    std::vector<int> overviewCount_;
};

}  // namespace nesdr
