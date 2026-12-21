#include "explorer/rf_explorer_db.hpp"

#include "scanner/signal_class.hpp"
#include "util/paths.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>
#endif

namespace nesdr {
namespace {

std::string lowerCopy(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool containsInsensitive(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    return lowerCopy(hay).find(lowerCopy(needle)) != std::string::npos;
}

double matchWindowHz(double bandwidthHz) {
    return std::max(RfExplorerDatabase::kMergeToleranceHz, bandwidthHz * 0.5);
}

void recommendFromBand(RfExplorerSignal& signal) {
    if (const BandPlan* band = bandForFrequency(signal.peakHz, Region::All)) {
        signal.recommendedMode = demodModeName(band->mode);
        signal.recommendedBandwidthHz = band->bandwidthHz;
        return;
    }
    if (signal.peakHz < 30.0e6) {
        signal.recommendedMode = "AM";
        signal.recommendedBandwidthHz = 10000.0f;
    } else if (signal.shape == "Wideband Broadcast" || (signal.peakHz >= 87.5e6 && signal.peakHz <= 108.0e6)) {
        signal.recommendedMode = "WFM";
        signal.recommendedBandwidthHz = 150000.0f;
    } else if (signal.shape == "Narrowband Carrier") {
        signal.recommendedMode = "CW";
        signal.recommendedBandwidthHz = 500.0f;
    } else {
        signal.recommendedMode = "NFM";
        signal.recommendedBandwidthHz = 12500.0f;
    }
}

bool unusualBandwidth(const RfExplorerSignal& signal) {
    const double bw = signal.maxBandwidthKhz > 0.0 ? signal.maxBandwidthKhz : signal.bandwidthKhz;
    if (bw <= 0.0) return false;
    if (signal.peakHz >= 87.5e6 && signal.peakHz <= 108.0e6) return bw < 40.0 || bw > 280.0;
    if (signal.peakHz >= 174.0e6 && signal.peakHz <= 240.0e6) return bw > 1800.0;
    if (bw > 400.0) return true;
    if (bw < 0.4 && signal.peakSnrDb >= 12.0f) return true;
    return false;
}

nlohmann::json signalToJson(const RfExplorerSignal& s) {
    return nlohmann::json{{"id", s.id},
                          {"peak_hz", s.peakHz},
                          {"centroid_hz", s.centroidHz},
                          {"bandwidth_khz", s.bandwidthKhz},
                          {"max_bandwidth_khz", s.maxBandwidthKhz},
                          {"peak_snr_db", s.peakSnrDb},
                          {"avg_snr_db", s.avgSnrDb},
                          {"noise_floor_db", s.noiseFloorDb},
                          {"shape", s.shape},
                          {"hit_count", s.hitCount},
                          {"sweeps_seen", s.sweepsSeen},
                          {"total_sweeps_at_freq", s.totalSweepsAtFreq},
                          {"duty_cycle_pct", s.dutyCyclePct},
                          {"first_seen_utc", s.firstSeenUtc},
                          {"last_seen_utc", s.lastSeenUtc},
                          {"first_sweep", s.firstSweep},
                          {"recent_snr_history", s.recentSnrHistory},
                          {"known", s.known},
                          {"starred", s.starred},
                          {"interesting_dismissed", s.interestingDismissed},
                          {"user_marked_known", s.userMarkedKnown},
                          {"user_marked_unknown", s.userMarkedUnknown},
                          {"name", s.name},
                          {"service", s.service},
                          {"band_explanation", s.bandExplanation},
                          {"notes", s.notes},
                          {"match_kind", s.matchKind},
                          {"interesting_reason", s.interestingReason},
                          {"recommended_mode", s.recommendedMode},
                          {"recommended_bandwidth_hz", s.recommendedBandwidthHz}};
}

RfExplorerSignal signalFromJson(const nlohmann::json& j) {
    RfExplorerSignal s;
    s.id = j.value("id", "");
    s.peakHz = j.value("peak_hz", 0.0);
    s.centroidHz = j.value("centroid_hz", s.peakHz);
    s.bandwidthKhz = j.value("bandwidth_khz", 0.0);
    s.maxBandwidthKhz = j.value("max_bandwidth_khz", s.bandwidthKhz);
    s.peakSnrDb = j.value("peak_snr_db", 0.0f);
    s.avgSnrDb = j.value("avg_snr_db", 0.0f);
    s.noiseFloorDb = j.value("noise_floor_db", -120.0f);
    s.shape = j.value("shape", "");
    s.hitCount = j.value("hit_count", 0);
    s.sweepsSeen = j.value("sweeps_seen", 0);
    s.totalSweepsAtFreq = j.value("total_sweeps_at_freq", 0);
    s.dutyCyclePct = j.value("duty_cycle_pct", 0.0f);
    s.firstSeenUtc = j.value("first_seen_utc", static_cast<int64_t>(0));
    s.lastSeenUtc = j.value("last_seen_utc", static_cast<int64_t>(0));
    s.firstSweep = j.value("first_sweep", 0);
    if (j.contains("recent_snr_history") && j["recent_snr_history"].is_array()) {
        for (const auto& v : j["recent_snr_history"]) s.recentSnrHistory.push_back(v.get<float>());
        if (static_cast<int>(s.recentSnrHistory.size()) > RfExplorerDatabase::kHistoryLimit) {
            s.recentSnrHistory.erase(s.recentSnrHistory.begin(),
                                     s.recentSnrHistory.end() - RfExplorerDatabase::kHistoryLimit);
        }
    }
    s.known = j.value("known", false);
    s.starred = j.value("starred", false);
    s.interestingDismissed = j.value("interesting_dismissed", false);
    s.userMarkedKnown = j.value("user_marked_known", false);
    s.userMarkedUnknown = j.value("user_marked_unknown", false);
    s.name = j.value("name", "");
    s.service = j.value("service", "");
    s.bandExplanation = j.value("band_explanation", "");
    s.notes = j.value("notes", "");
    s.matchKind = j.value("match_kind", "");
    s.interestingReason = j.value("interesting_reason", "");
    s.recommendedMode = j.value("recommended_mode", "NFM");
    s.recommendedBandwidthHz = j.value("recommended_bandwidth_hz", 12500.0f);
    return s;
}

bool atomicWrite(const std::filesystem::path& path, const std::string& body) {
    ensureDir(path.parent_path());
    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out << body;
        out.flush();
        if (!out) return false;
    }
#ifndef _WIN32
    const int fd = ::open(tmp.c_str(), O_RDONLY);
    if (fd >= 0) {
        ::fsync(fd);
        ::close(fd);
    }
#endif
    std::error_code ec;
#ifdef _WIN32
    std::filesystem::remove(path, ec);
    ec.clear();
#endif
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

}  // namespace

void RfExplorerDatabase::setPath(std::filesystem::path path) { path_ = std::move(path); }

void RfExplorerDatabase::setCatalog(const FrequencyDatabase* freqDb, Region region, std::vector<Bookmark> bookmarks,
                                    std::vector<CivilianStation> stations) {
    std::lock_guard<std::mutex> lock(mu_);
    freqDb_ = freqDb;
    region_ = region;
    bookmarks_ = std::move(bookmarks);
    stations_ = std::move(stations);
    reclassifyAllLocked();
}

bool RfExplorerDatabase::overlaps(const RfExplorerSignal& signal, const RfDetection& detection) {
    const double signalBw = std::max(signal.maxBandwidthKhz, signal.bandwidthKhz) * 1000.0;
    const double window = std::max(kMergeToleranceHz, 0.5 * (signalBw + detection.bandwidthHz));
    if (std::fabs(signal.peakHz - detection.peakHz) <= window) return true;
    if (std::fabs(signal.centroidHz - detection.centroidHz) <= window) return true;
    const double a0 = signal.peakHz - signalBw * 0.5;
    const double a1 = signal.peakHz + signalBw * 0.5;
    const double b0 = detection.peakHz - detection.bandwidthHz * 0.5;
    const double b1 = detection.peakHz + detection.bandwidthHz * 0.5;
    return a0 <= b1 && b0 <= a1;
}

void RfExplorerDatabase::refreshInteresting(RfExplorerSignal& signal, int currentSweep) {
    signal.interestingReason.clear();
    if (signal.interestingDismissed && !signal.starred) return;
    if (signal.starred) {
        signal.interestingReason = "Starred";
        return;
    }
    if (signal.interestingDismissed) return;
    if (!signal.known && signal.peakSnrDb >= 20.0f) {
        signal.interestingReason = "Strong unknown";
        return;
    }
    if (signal.sweepsSeen >= 2 && signal.dutyCyclePct >= 5.0f && signal.dutyCyclePct <= 80.0f) {
        signal.interestingReason = "Intermittent burst";
        return;
    }
    if (unusualBandwidth(signal)) {
        signal.interestingReason = "Unusual bandwidth";
        return;
    }
    if (signal.firstSweep > 1 && currentSweep >= signal.firstSweep) {
        signal.interestingReason = "New overnight hit";
    }
}

bool RfExplorerDatabase::isInteresting(const RfExplorerSignal& signal) {
    return !signal.interestingReason.empty();
}

std::string RfExplorerDatabase::csvEscape(const std::string& text) {
    if (text.find_first_of(",\"\n") == std::string::npos) return text;
    std::string out = "\"";
    for (char c : text) {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

void RfExplorerDatabase::classifyLocked(RfExplorerSignal& signal) const {
    signal.bandExplanation.clear();
    recommendFromBand(signal);

    const double window = matchWindowHz(std::max(signal.bandwidthKhz, signal.maxBandwidthKhz) * 1000.0);
    std::string matchedName;
    std::string matchedService;
    std::string matchKind;

    for (const auto& bookmark : bookmarks_) {
        if (std::fabs(bookmark.frequencyHz - signal.peakHz) <= window) {
            matchedName = bookmark.name;
            matchedService = bookmark.group.empty() ? "Bookmark" : bookmark.group;
            matchKind = "bookmark";
            signal.recommendedMode = demodModeName(bookmark.mode);
            signal.recommendedBandwidthHz = bookmark.bandwidthHz;
            break;
        }
    }

    if (matchKind.empty()) {
        for (const auto& channel : allStandardChannels()) {
            if (!FrequencyDatabase::regionVisible(regionName(channel.region), region_) && channel.region != Region::All) {
                continue;
            }
            if (std::fabs(channel.frequencyHz - signal.peakHz) <= window) {
                matchedName = channel.name.empty() ? channel.label : channel.name;
                matchedService = channel.group;
                matchKind = "channel";
                signal.recommendedMode = demodModeName(channel.mode);
                signal.recommendedBandwidthHz = channel.bandwidthHz;
                break;
            }
        }
    }

    if (matchKind.empty()) {
        for (const auto& station : stations_) {
            const double hz = static_cast<double>(station.freqKhz) * 1000.0;
            if (hz <= 0.0) continue;
            const double tol = station.band.find("FM") != std::string::npos ? 80000.0 : 5000.0;
            if (std::fabs(hz - signal.peakHz) <= std::max(tol, window)) {
                matchedName = station.station;
                matchedService = station.band.empty() ? "Civilian radio" : station.band;
                matchKind = "station";
                if (station.band.find("FM") != std::string::npos) {
                    signal.recommendedMode = "WFM";
                    signal.recommendedBandwidthHz = 150000.0f;
                } else if (station.band.find("AM") != std::string::npos || station.band.find("MW") != std::string::npos) {
                    signal.recommendedMode = "AM";
                    signal.recommendedBandwidthHz = 10000.0f;
                }
                break;
            }
        }
    }

    if (freqDb_) {
        const FreqLookup lookup = freqDb_->lookup(signal.peakHz, region_);
        signal.bandExplanation = lookup.explanation();
        if (matchKind.empty()) {
            for (const auto& entry : lookup.matches) {
                const bool point = !entry.range;
                const double span = entry.range ? (entry.endHz - entry.startHz) : 0.0;
                const bool narrowAllocation = entry.layer == FreqLayer::Allocation && entry.range && span > 0.0 &&
                                              span <= 500000.0;
                if (!point && !narrowAllocation) continue;
                if (point && std::fabs(entry.frequencyHz - signal.peakHz) > std::max(entry.toleranceHz, window)) continue;
                matchedName = entry.label;
                matchedService = entry.category.empty() ? freqLayerName(entry.layer) : entry.category;
                matchKind = point ? "service" : "allocation";
                if (!entry.recommendedMode.empty()) signal.recommendedMode = entry.recommendedMode;
                if (entry.recommendedBandwidthHz > 0.0f) signal.recommendedBandwidthHz = entry.recommendedBandwidthHz;
                break;
            }
        }
        if (signal.bandExplanation.empty()) {
            if (const FreqEntry* best = lookup.best()) signal.bandExplanation = best->description;
        }
    }

    if (signal.userMarkedUnknown) {
        signal.known = false;
        signal.matchKind = "user";
        if (signal.name.empty()) signal.name = "Unknown";
    } else if (signal.userMarkedKnown) {
        signal.known = true;
        signal.matchKind = "user";
        if (signal.service.empty()) signal.service = "User identified";
    } else if (!matchKind.empty()) {
        signal.known = true;
        signal.matchKind = matchKind;
        if (!signal.userMarkedKnown) {
            signal.name = matchedName;
            signal.service = matchedService;
        }
    } else {
        signal.known = false;
        signal.matchKind.clear();
        if (!signal.userMarkedKnown && (signal.name.empty() || signal.name == "Unknown")) signal.name = "Unknown";
        if (!signal.userMarkedKnown) signal.service.clear();
    }
}

void RfExplorerDatabase::reclassifyAllLocked() {
    for (auto& signal : signals_) {
        classifyLocked(signal);
        refreshInteresting(signal, sweepCount_);
    }
}

void RfExplorerDatabase::observe(const RfDetection& detection, int sweepIndex, int64_t nowUtc) {
    if (detection.peakHz <= 0.0) return;
    std::lock_guard<std::mutex> lock(mu_);
    RfExplorerSignal* found = nullptr;
    double best = 1.0e18;
    for (auto& signal : signals_) {
        if (!overlaps(signal, detection)) continue;
        const double delta = std::fabs(signal.peakHz - detection.peakHz);
        if (delta < best) {
            best = delta;
            found = &signal;
        }
    }
    if (!found) {
        RfExplorerSignal signal;
        const long long rounded = std::llround(detection.peakHz);
        signal.id = "rf-" + std::to_string(rounded) + "-" + std::to_string(signals_.size() + 1);
        signal.peakHz = detection.peakHz;
        signal.centroidHz = detection.centroidHz;
        signal.bandwidthKhz = detection.bandwidthHz / 1000.0;
        signal.maxBandwidthKhz = signal.bandwidthKhz;
        signal.peakSnrDb = detection.peakSnrDb;
        signal.avgSnrDb = detection.avgSnrDb;
        signal.noiseFloorDb = detection.noiseFloorDb;
        signal.shape = detection.shape;
        signal.hitCount = 1;
        signal.firstSeenUtc = nowUtc;
        signal.lastSeenUtc = nowUtc;
        signal.firstSweep = std::max(1, sweepIndex);
        signal.seenThisSweep = true;
        signal.recentSnrHistory.push_back(detection.peakSnrDb);
        classifyLocked(signal);
        refreshInteresting(signal, sweepIndex);
        signals_.push_back(std::move(signal));
        return;
    }

    found->hitCount += 1;
    found->seenThisSweep = true;
    found->lastSeenUtc = nowUtc;
    if (detection.peakSnrDb >= found->peakSnrDb) {
        found->peakHz = detection.peakHz;
        found->peakSnrDb = detection.peakSnrDb;
        found->shape = detection.shape.empty() ? found->shape : detection.shape;
    }
    found->centroidHz = 0.7 * found->centroidHz + 0.3 * detection.centroidHz;
    found->bandwidthKhz = detection.bandwidthHz / 1000.0;
    found->maxBandwidthKhz = std::max(found->maxBandwidthKhz, found->bandwidthKhz);
    found->avgSnrDb = (found->avgSnrDb * static_cast<float>(found->hitCount - 1) + detection.avgSnrDb) /
                      static_cast<float>(found->hitCount);
    found->noiseFloorDb = detection.noiseFloorDb;
    found->recentSnrHistory.push_back(detection.peakSnrDb);
    if (static_cast<int>(found->recentSnrHistory.size()) > kHistoryLimit) {
        found->recentSnrHistory.erase(found->recentSnrHistory.begin());
    }
    classifyLocked(*found);
    refreshInteresting(*found, sweepIndex);
}

void RfExplorerDatabase::finishSweep(int sweepIndex, double startHz, double endHz, int64_t nowUtc) {
    std::lock_guard<std::mutex> lock(mu_);
    sweepCount_ = std::max(sweepCount_, sweepIndex);
    for (auto& signal : signals_) {
        if (signal.peakHz + 0.5 < startHz || signal.peakHz - 0.5 > endHz) {
            signal.seenThisSweep = false;
            continue;
        }
        signal.totalSweepsAtFreq += 1;
        if (signal.seenThisSweep) signal.sweepsSeen += 1;
        signal.seenThisSweep = false;
        if (signal.totalSweepsAtFreq > 0) {
            signal.dutyCyclePct =
                100.0f * static_cast<float>(signal.sweepsSeen) / static_cast<float>(signal.totalSweepsAtFreq);
        }
        (void)nowUtc;
        refreshInteresting(signal, sweepCount_);
    }
}

void RfExplorerDatabase::configureOverview(double startHz, double endHz, int bins) {
    std::lock_guard<std::mutex> lock(mu_);
    bins = std::clamp(bins, 2048, 4096);
    if (overview_.startHz == startHz && overview_.endHz == endHz && static_cast<int>(overview_.maxHoldDb.size()) == bins) {
        return;
    }
    overview_.startHz = startHz;
    overview_.endHz = endHz;
    overview_.maxHoldDb.assign(static_cast<size_t>(bins), -140.0f);
    overview_.averageDb.assign(static_cast<size_t>(bins), -140.0f);
    overview_.sweeps = 0;
    overviewSum_.assign(static_cast<size_t>(bins), 0.0);
    overviewCount_.assign(static_cast<size_t>(bins), 0);
}

void RfExplorerDatabase::accumulateOverview(double hz, float db) {
    std::lock_guard<std::mutex> lock(mu_);
    if (overview_.maxHoldDb.empty() || overview_.endHz <= overview_.startHz) return;
    if (hz < overview_.startHz || hz > overview_.endHz) return;
    const double span = overview_.endHz - overview_.startHz;
    const int bins = static_cast<int>(overview_.maxHoldDb.size());
    int index = static_cast<int>(((hz - overview_.startHz) / span) * static_cast<double>(bins));
    index = std::clamp(index, 0, bins - 1);
    const size_t i = static_cast<size_t>(index);
    overview_.maxHoldDb[i] = std::max(overview_.maxHoldDb[i], db);
    if (overviewSum_.size() != overview_.maxHoldDb.size()) {
        overviewSum_.assign(overview_.maxHoldDb.size(), 0.0);
        overviewCount_.assign(overview_.maxHoldDb.size(), 0);
    }
    overviewSum_[i] += db;
    overviewCount_[i] += 1;
}

void RfExplorerDatabase::finishOverviewSweep() {
    std::lock_guard<std::mutex> lock(mu_);
    overview_.sweeps += 1;
    for (size_t i = 0; i < overview_.averageDb.size(); ++i) {
        if (i < overviewCount_.size() && overviewCount_[i] > 0) {
            const float mean = static_cast<float>(overviewSum_[i] / static_cast<double>(overviewCount_[i]));
            if (overview_.sweeps <= 1) overview_.averageDb[i] = mean;
            else overview_.averageDb[i] = 0.7f * overview_.averageDb[i] + 0.3f * mean;
        }
    }
    std::fill(overviewSum_.begin(), overviewSum_.end(), 0.0);
    std::fill(overviewCount_.begin(), overviewCount_.end(), 0);
}

bool RfExplorerDatabase::writeJsonFile(const std::filesystem::path& path) const {
    nlohmann::json root;
    root["version"] = 1;
    root["sweep_count"] = sweepCount_;
    root["session_notes"] = sessionNotes_;
    root["overview"] = {{"start_hz", overview_.startHz},
                        {"end_hz", overview_.endHz},
                        {"sweeps", overview_.sweeps},
                        {"max_hold_db", overview_.maxHoldDb},
                        {"average_db", overview_.averageDb}};
    root["signals"] = nlohmann::json::array();
    for (const auto& signal : signals_) root["signals"].push_back(signalToJson(signal));
    return atomicWrite(path, root.dump(2));
}

bool RfExplorerDatabase::saveAtomic() const {
    if (path_.empty()) return false;
    std::lock_guard<std::mutex> lock(mu_);
    return writeJsonFile(path_);
}

bool RfExplorerDatabase::exportJson(const std::filesystem::path& path) const {
    std::lock_guard<std::mutex> lock(mu_);
    return writeJsonFile(path);
}

bool RfExplorerDatabase::exportCsv(const std::filesystem::path& path) const {
    std::lock_guard<std::mutex> lock(mu_);
    ensureDir(path.parent_path());
    std::ofstream out(path, std::ios::trunc);
    if (!out) return false;
    out << "id,frequency_hz,centroid_hz,name,service,class,shape,bandwidth_khz,peak_snr_db,avg_snr_db,"
           "hit_count,duty_cycle_pct,first_seen_utc,last_seen_utc,interesting_reason,notes\n";
    for (const auto& s : signals_) {
        const char* klass = s.known ? "known" : "unknown";
        out << csvEscape(s.id) << ',' << s.peakHz << ',' << s.centroidHz << ',' << csvEscape(s.name) << ','
            << csvEscape(s.service) << ',' << klass << ',' << csvEscape(s.shape) << ',' << s.bandwidthKhz << ','
            << s.peakSnrDb << ',' << s.avgSnrDb << ',' << s.hitCount << ',' << s.dutyCyclePct << ',' << s.firstSeenUtc
            << ',' << s.lastSeenUtc << ',' << csvEscape(s.interestingReason) << ',' << csvEscape(s.notes) << '\n';
    }
    return static_cast<bool>(out);
}

bool RfExplorerDatabase::load() {
    if (path_.empty()) return false;
    std::ifstream in(path_);
    if (!in) return false;
    nlohmann::json root;
    try {
        in >> root;
    } catch (...) {
        return false;
    }
    std::lock_guard<std::mutex> lock(mu_);
    signals_.clear();
    sweepCount_ = root.value("sweep_count", 0);
    sessionNotes_ = root.value("session_notes", "");
    if (root.contains("signals") && root["signals"].is_array()) {
        for (const auto& item : root["signals"]) signals_.push_back(signalFromJson(item));
    }
    if (root.contains("overview") && root["overview"].is_object()) {
        const auto& ov = root["overview"];
        overview_.startHz = ov.value("start_hz", overview_.startHz);
        overview_.endHz = ov.value("end_hz", overview_.endHz);
        overview_.sweeps = ov.value("sweeps", 0);
        overview_.maxHoldDb.clear();
        overview_.averageDb.clear();
        if (ov.contains("max_hold_db") && ov["max_hold_db"].is_array()) {
            for (const auto& v : ov["max_hold_db"]) overview_.maxHoldDb.push_back(v.get<float>());
        }
        if (ov.contains("average_db") && ov["average_db"].is_array()) {
            for (const auto& v : ov["average_db"]) overview_.averageDb.push_back(v.get<float>());
        }
    }
    overviewSum_.assign(overview_.maxHoldDb.size(), 0.0);
    overviewCount_.assign(overview_.maxHoldDb.size(), 0);
    reclassifyAllLocked();
    return true;
}

void RfExplorerDatabase::clear() {
    std::lock_guard<std::mutex> lock(mu_);
    signals_.clear();
    sweepCount_ = 0;
    sessionNotes_.clear();
    std::fill(overview_.maxHoldDb.begin(), overview_.maxHoldDb.end(), -140.0f);
    std::fill(overview_.averageDb.begin(), overview_.averageDb.end(), -140.0f);
    overview_.sweeps = 0;
    std::fill(overviewSum_.begin(), overviewSum_.end(), 0.0);
    std::fill(overviewCount_.begin(), overviewCount_.end(), 0);
}

void RfExplorerDatabase::setSessionNotes(std::string notes) {
    std::lock_guard<std::mutex> lock(mu_);
    sessionNotes_ = std::move(notes);
}

std::string RfExplorerDatabase::sessionNotes() const {
    std::lock_guard<std::mutex> lock(mu_);
    return sessionNotes_;
}

int RfExplorerDatabase::sweepCount() const {
    std::lock_guard<std::mutex> lock(mu_);
    return sweepCount_;
}

void RfExplorerDatabase::setSweepCount(int count) {
    std::lock_guard<std::mutex> lock(mu_);
    sweepCount_ = count;
}

std::vector<RfExplorerSignal> RfExplorerDatabase::signals() const {
    std::lock_guard<std::mutex> lock(mu_);
    return signals_;
}

RfSpectrumOverview RfExplorerDatabase::overview() const {
    std::lock_guard<std::mutex> lock(mu_);
    return overview_;
}

bool RfExplorerDatabase::signalById(const std::string& id, RfExplorerSignal& out) const {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto& signal : signals_) {
        if (signal.id == id) {
            out = signal;
            return true;
        }
    }
    return false;
}

RfExplorerSignal* RfExplorerDatabase::findLocked(const std::string& id) {
    for (auto& signal : signals_) {
        if (signal.id == id) return &signal;
    }
    return nullptr;
}

void RfExplorerDatabase::star(const std::string& id, bool on) {
    std::lock_guard<std::mutex> lock(mu_);
    if (auto* signal = findLocked(id)) {
        signal->starred = on;
        if (on) signal->interestingDismissed = false;
        refreshInteresting(*signal, sweepCount_);
    }
}

void RfExplorerDatabase::dismissInteresting(const std::string& id, bool dismissed) {
    std::lock_guard<std::mutex> lock(mu_);
    if (auto* signal = findLocked(id)) {
        signal->interestingDismissed = dismissed;
        if (dismissed) signal->starred = false;
        refreshInteresting(*signal, sweepCount_);
    }
}

void RfExplorerDatabase::markKnown(const std::string& id, const std::string& name, const std::string& notes) {
    std::lock_guard<std::mutex> lock(mu_);
    if (auto* signal = findLocked(id)) {
        signal->userMarkedKnown = true;
        signal->userMarkedUnknown = false;
        if (!name.empty()) signal->name = name;
        if (!notes.empty()) signal->notes = notes;
        classifyLocked(*signal);
        refreshInteresting(*signal, sweepCount_);
    }
}

void RfExplorerDatabase::markUnknown(const std::string& id) {
    std::lock_guard<std::mutex> lock(mu_);
    if (auto* signal = findLocked(id)) {
        signal->userMarkedUnknown = true;
        signal->userMarkedKnown = false;
        classifyLocked(*signal);
        refreshInteresting(*signal, sweepCount_);
    }
}

void RfExplorerDatabase::setNotes(const std::string& id, const std::string& notes) {
    std::lock_guard<std::mutex> lock(mu_);
    if (auto* signal = findLocked(id)) signal->notes = notes;
}

std::vector<RfExplorerSignal> RfExplorerDatabase::query(RfListKind kind, const RfListFilter& filter) const {
    std::lock_guard<std::mutex> lock(mu_);
    std::vector<RfExplorerSignal> out;
    for (const auto& signal : signals_) {
        if (kind == RfListKind::Known && !signal.known) continue;
        if (kind == RfListKind::Unknown && signal.known) continue;
        if (kind == RfListKind::Interesting && !isInteresting(signal)) continue;
        if (signal.peakSnrDb < filter.minSnrDb) continue;
        if (signal.hitCount < filter.minHits) continue;
        const double bw = signal.maxBandwidthKhz > 0.0 ? signal.maxBandwidthKhz : signal.bandwidthKhz;
        if (bw < filter.minBandwidthKhz) continue;
        if (filter.maxBandwidthKhz > 0.0 && bw > filter.maxBandwidthKhz) continue;
        if (!filter.query.empty()) {
            const std::string blob = signal.name + " " + signal.service + " " + signal.shape + " " + signal.notes + " " +
                                     signal.bandExplanation + " " + signal.interestingReason;
            char freq[32];
            std::snprintf(freq, sizeof(freq), "%.4f", signal.peakHz / 1e6);
            if (!containsInsensitive(blob, filter.query) && std::string(freq).find(filter.query) == std::string::npos) {
                continue;
            }
        }
        out.push_back(signal);
    }
    std::sort(out.begin(), out.end(), [&](const RfExplorerSignal& a, const RfExplorerSignal& b) {
        auto less = [&](auto av, auto bv) { return filter.descending ? av > bv : av < bv; };
        switch (filter.sort) {
            case RfSortKey::PeakSnr: return less(a.peakSnrDb, b.peakSnrDb);
            case RfSortKey::Hits: return less(a.hitCount, b.hitCount);
            case RfSortKey::DutyCycle: return less(a.dutyCyclePct, b.dutyCyclePct);
            case RfSortKey::Bandwidth: return less(a.maxBandwidthKhz, b.maxBandwidthKhz);
            case RfSortKey::LastSeen: return less(a.lastSeenUtc, b.lastSeenUtc);
            case RfSortKey::Frequency:
            default: return less(a.peakHz, b.peakHz);
        }
    });
    return out;
}

int RfExplorerDatabase::count(RfListKind kind) const {
    RfListFilter filter;
    return static_cast<int>(query(kind, filter).size());
}

}  // namespace nesdr
