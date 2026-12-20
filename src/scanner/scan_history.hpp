#pragma once

#include "scanner/signal_class.hpp"
#include "util/types.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace nesdr {

struct ScanSignal {
    std::string firstSeen;
    std::string lastSeen;
    int hitCount = 1;
    double frequencyHz = 0.0;
    std::string wavelength;
    std::string bandName;
    std::string channelName;
    float peakDbfs = -120.0f;
    std::string sUnit;
    float snrDb = 0.0f;
    float bandwidthHz = 0.0f;
    DemodMode mode = DemodMode::NFM;
    std::string category;
    std::string decoded;
    std::string dbLabel;
    std::string dbDescription;
    std::string dbCategory;
};

struct ScanSession {
    std::string id;
    std::string started;
    std::string ended;
    std::string kind;
    std::string region;
    std::vector<ScanSignal> signals;
};

enum class ScanSort { Strength, Content, Frequency, Band, Hits, Recent };

class ScanHistoryStore {
public:
    explicit ScanHistoryStore(std::filesystem::path dir = {});

    void setDirectory(std::filesystem::path dir);
    const std::filesystem::path& directory() const { return dir_; }

    ScanSession beginSession(const std::string& kind, const std::string& region);
    void record(ScanSession& session, ScanSignal signal);
    void finishSession(ScanSession& session);

    std::vector<ScanSignal> master() const;
    std::vector<ScanSession> sessions() const;
    bool load();

    static std::vector<ScanSignal> sorted(std::vector<ScanSignal> in, ScanSort sort);
    static std::vector<ScanSignal> filtered(const std::vector<ScanSignal>& in, const std::string& category,
                                            const std::string& query);
    static bool exportCsv(const std::filesystem::path& path, const std::vector<ScanSignal>& signals);
    static bool exportJson(const std::filesystem::path& path, const std::vector<ScanSignal>& signals);

private:
    void saveMaster() const;
    void saveSession(const ScanSession& session) const;
    void mergeMaster(const ScanSignal& signal);

    std::filesystem::path dir_;
    std::vector<ScanSignal> master_;
    std::vector<ScanSession> sessions_;
};

std::filesystem::path defaultScansDir();

}  // namespace nesdr
