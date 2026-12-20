#include "civilian/civilian_db.hpp"

#include "freqdb/http_get.hpp"
#include "util/paths.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#ifndef _WIN32
#include <unistd.h>
#endif
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace nesdr {
namespace {

std::string trimCopy(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.erase(s.begin());
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.pop_back();
    }
    return s;
}

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string latin1ToUtf8(const std::string& raw) {
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (c < 0x80) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back(static_cast<char>(0xC0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
        }
    }
    return out;
}

std::vector<std::string> splitCsvLine(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    cur.push_back('"');
                    ++i;
                } else {
                    quoted = false;
                }
            } else {
                cur.push_back(c);
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            out.push_back(trimCopy(cur));
            cur.clear();
        } else if (c != '\r') {
            cur.push_back(c);
        }
    }
    out.push_back(trimCopy(cur));
    return out;
}

int parseKhz(const std::string& text) {
    if (text.empty()) return 0;
    try {
        return static_cast<int>(std::lround(std::stod(text)));
    } catch (...) {
        return 0;
    }
}

double parseCoord(const std::string& text, bool& ok) {
    ok = false;
    if (text.empty()) return 0.0;
    try {
        const double v = std::stod(text);
        ok = true;
        return v;
    } catch (...) {
        return 0.0;
    }
}

bool containsFold(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    return lowerCopy(hay).find(lowerCopy(needle)) != std::string::npos;
}

std::string exeDir() {
#ifdef _WIN32
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    return std::filesystem::path(buf).parent_path().string();
#else
    char buf[4096] = {};
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) return std::filesystem::path(std::string(buf, static_cast<size_t>(n))).parent_path().string();
    return std::filesystem::current_path().string();
#endif
}

bool writeBody(const std::filesystem::path& path, const std::string& body) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out.write(body.data(), static_cast<std::streamsize>(body.size()));
    return static_cast<bool>(out);
}

std::string readFileBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Minimal Ofcom parsers used when Sync Online refreshes the UK registers.
std::vector<CivilianStation> parseOfcomFm(const std::string& latin1) {
    std::vector<CivilianStation> out;
    std::istringstream in(latin1ToUtf8(latin1));
    std::string line;
    if (!std::getline(in, line)) return out;
    auto header = splitCsvLine(line);
    auto col = [&](const char* name) {
        for (size_t i = 0; i < header.size(); ++i) {
            if (header[i] == name) return static_cast<int>(i);
        }
        return -1;
    };
    const int iStation = col("Station");
    const int iArea = col("Area");
    const int iSite = col("Site");
    const int iFreq = col("Frequency");
    const int iPs = col("RDS PS");
    const int iLat = col("Lat");
    const int iLon = col("Long");
    while (std::getline(in, line)) {
        auto cells = splitCsvLine(line);
        auto at = [&](int i) { return i >= 0 && i < static_cast<int>(cells.size()) ? cells[static_cast<size_t>(i)] : ""; };
        CivilianStation s;
        s.country = "UK";
        s.region = at(iArea);
        s.station = at(iStation);
        s.band = "FM";
        try {
            s.freqKhz = static_cast<int>(std::lround(std::stod(at(iFreq)) * 1000.0));
        } catch (...) {
            continue;
        }
        s.rdsPs = at(iPs);
        s.site = at(iSite);
        bool latOk = false, lonOk = false;
        s.lat = parseCoord(at(iLat), latOk);
        s.lon = parseCoord(at(iLon), lonOk);
        s.hasCoord = latOk && lonOk;
        s.source = "Ofcom";
        if (!s.station.empty() && s.freqKhz > 0) out.push_back(std::move(s));
    }
    return out;
}

std::vector<CivilianStation> parseOfcomAm(const std::string& latin1) {
    std::vector<CivilianStation> out;
    std::istringstream in(latin1ToUtf8(latin1));
    std::string line;
    if (!std::getline(in, line)) return out;
    auto header = splitCsvLine(line);
    auto col = [&](const char* name) {
        for (size_t i = 0; i < header.size(); ++i) {
            if (header[i] == name) return static_cast<int>(i);
        }
        return -1;
    };
    const int iStation = col("Station");
    const int iArea = col("Area");
    const int iSite = col("Site");
    const int iFreq = col("Frequency");
    const int iLat = col("Lat");
    const int iLon = col("Long");
    while (std::getline(in, line)) {
        auto cells = splitCsvLine(line);
        auto at = [&](int i) { return i >= 0 && i < static_cast<int>(cells.size()) ? cells[static_cast<size_t>(i)] : ""; };
        CivilianStation s;
        s.country = "UK";
        s.region = at(iArea);
        s.station = at(iStation);
        s.band = "AM/MW";
        s.freqKhz = parseKhz(at(iFreq));
        s.site = at(iSite);
        bool latOk = false, lonOk = false;
        s.lat = parseCoord(at(iLat), latOk);
        s.lon = parseCoord(at(iLon), lonOk);
        s.hasCoord = latOk && lonOk;
        s.source = "Ofcom";
        if (!s.station.empty() && s.freqKhz > 0) out.push_back(std::move(s));
    }
    return out;
}

std::vector<CivilianStation> parseOfcomDab(const std::string& latin1) {
    std::vector<CivilianStation> out;
    std::istringstream in(latin1ToUtf8(latin1));
    std::string line;
    if (!std::getline(in, line)) return out;
    auto header = splitCsvLine(line);
    auto col = [&](const std::string& name) {
        for (size_t i = 0; i < header.size(); ++i) {
            if (header[i] == name) return static_cast<int>(i);
        }
        return -1;
    };
    const int iEns = col("Ensemble");
    const int iArea = col("Ensemble Area");
    const int iTxArea = col("Transmitter Area");
    const int iEid = col("EID");
    const int iSite = col("Site");
    const int iFreq = col("Freq.");
    const int iBlock = col("Block");
    const int iLat = col("Lat");
    const int iLon = col("Long");
    std::vector<int> labels;
    for (int n = 1; n <= 32; ++n) labels.push_back(col("Serv Label" + std::to_string(n)));
    while (std::getline(in, line)) {
        auto cells = splitCsvLine(line);
        auto at = [&](int i) { return i >= 0 && i < static_cast<int>(cells.size()) ? cells[static_cast<size_t>(i)] : ""; };
        const std::string block = at(iBlock);
        int freq = 0;
        try {
            freq = static_cast<int>(std::lround(std::stod(at(iFreq)) * 1000.0));
        } catch (...) {
            continue;
        }
        if (block.empty() || freq <= 0) continue;
        std::vector<std::string> services;
        for (int idx : labels) {
            const std::string label = at(idx);
            if (!label.empty()) services.push_back(label);
        }
        if (services.empty()) services.push_back(at(iEns).empty() ? at(iSite) : at(iEns));
        for (const auto& label : services) {
            CivilianStation s;
            s.country = "UK";
            s.region = at(iArea).empty() ? at(iTxArea) : at(iArea);
            s.station = label;
            s.band = "DAB";
            s.freqKhz = freq;
            s.dabBlock = block;
            s.dabEid = at(iEid);
            s.ensemble = at(iEns);
            s.site = at(iSite);
            bool latOk = false, lonOk = false;
            s.lat = parseCoord(at(iLat), latOk);
            s.lon = parseCoord(at(iLon), lonOk);
            s.hasCoord = latOk && lonOk;
            s.source = "Ofcom";
            out.push_back(std::move(s));
        }
    }
    return out;
}

}  // namespace

CivilianRadioDb::CivilianRadioDb() {
    bundledDir_ = findBundledDir();
    userDir_ = defaultUserDir();
}

CivilianRadioDb::~CivilianRadioDb() {
    if (syncThread_.joinable()) syncThread_.join();
}

void CivilianRadioDb::setBundledDir(std::filesystem::path dir) { bundledDir_ = std::move(dir); }

void CivilianRadioDb::setUserDir(std::filesystem::path dir) {
    userDir_ = std::move(dir);
    ensureDir(userDir_);
}

std::filesystem::path CivilianRadioDb::defaultUserDir() {
    auto dir = configDir() / "civilian_radio";
    ensureDir(dir);
    return dir;
}

std::filesystem::path CivilianRadioDb::findBundledDir() {
    namespace fs = std::filesystem;
#ifdef NESDR_CIVILIAN_DIR
    {
        const fs::path compiled = NESDR_CIVILIAN_DIR;
        if (fs::exists(compiled / "stations.csv")) return compiled;
    }
#endif
    const fs::path exe = exeDir();
    const fs::path candidates[] = {
        exe / "civilian_radio",
        exe / ".." / "assets" / "civilian_radio",
        fs::path("assets/civilian_radio"),
        fs::path("civilian_radio"),
        fs::path("../assets/civilian_radio"),
    };
    for (const auto& p : candidates) {
        std::error_code ec;
        if (fs::exists(p / "stations.csv", ec)) return p;
    }
    return fs::path("assets/civilian_radio");
}

bool CivilianRadioDb::loadNormalizedCsv(const std::filesystem::path& path, std::vector<CivilianStation>& out,
                                        bool append) {
    std::ifstream in(path);
    if (!in) return false;
    if (!append) out.clear();
    std::string line;
    if (!std::getline(in, line)) return false;
    auto header = splitCsvLine(line);
    auto col = [&](const char* name) {
        for (size_t i = 0; i < header.size(); ++i) {
            if (header[i] == name) return static_cast<int>(i);
        }
        return -1;
    };
    const int iCountry = col("country");
    const int iRegion = col("region");
    const int iStation = col("station");
    const int iBand = col("band");
    const int iFreq = col("freq_khz");
    const int iBlock = col("dab_block");
    const int iEid = col("dab_eid");
    const int iEns = col("ensemble");
    const int iPs = col("rds_ps");
    const int iSite = col("site");
    const int iLat = col("lat");
    const int iLon = col("lon");
    const int iSource = col("source");
    if (iStation < 0 || iBand < 0 || iFreq < 0) return false;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        auto cells = splitCsvLine(line);
        auto at = [&](int i) { return i >= 0 && i < static_cast<int>(cells.size()) ? cells[static_cast<size_t>(i)] : ""; };
        CivilianStation s;
        s.country = at(iCountry);
        s.region = at(iRegion);
        s.station = at(iStation);
        s.band = at(iBand);
        s.freqKhz = parseKhz(at(iFreq));
        s.dabBlock = at(iBlock);
        s.dabEid = at(iEid);
        s.ensemble = at(iEns);
        s.rdsPs = at(iPs);
        s.site = at(iSite);
        bool latOk = false, lonOk = false;
        s.lat = parseCoord(at(iLat), latOk);
        s.lon = parseCoord(at(iLon), lonOk);
        s.hasCoord = latOk && lonOk;
        s.source = at(iSource);
        if (!s.station.empty() && s.freqKhz > 0) out.push_back(std::move(s));
    }
    return true;
}

bool CivilianRadioDb::loadJson(const std::filesystem::path& path, std::vector<CivilianStation>& out) {
    std::ifstream in(path);
    if (!in) return false;
    nlohmann::json j;
    try {
        in >> j;
    } catch (...) {
        return false;
    }
    const nlohmann::json* arr = nullptr;
    if (j.is_array()) arr = &j;
    else if (j.contains("stations") && j["stations"].is_array()) arr = &j["stations"];
    if (!arr) return false;
    for (const auto& item : *arr) {
        if (!item.is_object()) continue;
        CivilianStation s;
        s.country = item.value("country", "");
        s.region = item.value("region", "");
        s.station = item.value("station", "");
        s.band = item.value("band", "");
        if (item.contains("freq_khz") && item["freq_khz"].is_number()) s.freqKhz = item["freq_khz"].get<int>();
        else s.freqKhz = parseKhz(item.value("freq_khz", ""));
        s.dabBlock = item.value("dab_block", "");
        s.dabEid = item.value("dab_eid", "");
        s.ensemble = item.value("ensemble", "");
        s.rdsPs = item.value("rds_ps", "");
        s.site = item.value("site", "");
        if (item.contains("lat") && item["lat"].is_number()) {
            s.lat = item["lat"].get<double>();
            s.hasCoord = true;
        }
        if (item.contains("lon") && item["lon"].is_number()) {
            s.lon = item["lon"].get<double>();
        } else {
            s.hasCoord = false;
        }
        s.source = item.value("source", "Import");
        if (!s.station.empty() && s.freqKhz > 0) out.push_back(std::move(s));
    }
    return true;
}

bool CivilianRadioDb::load() {
    const auto t0 = std::chrono::steady_clock::now();
    if (bundledDir_.empty()) bundledDir_ = findBundledDir();
    if (userDir_.empty()) userDir_ = defaultUserDir();
    stations_.clear();
    const auto bundled = bundledDir_ / "stations.csv";
    std::error_code ec;
    bundledBytes_ = std::filesystem::exists(bundled, ec) ? std::filesystem::file_size(bundled, ec) : 0;
    const bool ok = loadNormalizedCsv(bundled, stations_, false);
    if (std::filesystem::exists(userDir_ / "stations.csv")) {
        // A previous sync wrote a replacement normalised table.
        std::vector<CivilianStation> synced;
        if (loadNormalizedCsv(userDir_ / "stations.csv", synced, false) && !synced.empty()) {
            stations_ = std::move(synced);
        }
    }
    imported_.clear();
    if (std::filesystem::exists(userDir_ / "imported.csv")) {
        loadNormalizedCsv(userDir_ / "imported.csv", imported_, false);
    }
    if (std::filesystem::exists(userDir_ / "imported.json")) {
        loadJson(userDir_ / "imported.json", imported_);
    }
    stations_.insert(stations_.end(), imported_.begin(), imported_.end());
    rebuildIndexes();
    const auto t1 = std::chrono::steady_clock::now();
    lastLoadMs_ = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::lock_guard<std::mutex> lock(mu_);
    syncStatus_.stationCount = static_cast<int>(stations_.size());
    if (syncStatus_.message.empty()) {
        syncStatus_.message = ok ? "Civilian radio database loaded" : "Civilian radio database missing";
    }
    return ok;
}

void CivilianRadioDb::rebuildIndexes() {}

std::vector<std::string> CivilianRadioDb::countries() const {
    std::vector<std::string> out;
    for (const auto& s : stations_) {
        if (s.country.empty()) continue;
        if (std::find(out.begin(), out.end(), s.country) == out.end()) out.push_back(s.country);
    }
    std::sort(out.begin(), out.end());
    return out;
}

bool CivilianRadioDb::isEuropeCountry(const std::string& country) {
    return country != "US" && country != "USA" && !country.empty();
}

double CivilianRadioDb::distanceKm(double lat1, double lon1, double lat2, double lon2) {
    constexpr double kR = 6371.0;
    const double p1 = lat1 * 0.017453292519943295;
    const double p2 = lat2 * 0.017453292519943295;
    const double dp = (lat2 - lat1) * 0.017453292519943295;
    const double dl = (lon2 - lon1) * 0.017453292519943295;
    const double a = std::sin(dp / 2) * std::sin(dp / 2) +
                     std::cos(p1) * std::cos(p2) * std::sin(dl / 2) * std::sin(dl / 2);
    return 2.0 * kR * std::asin(std::min(1.0, std::sqrt(a)));
}

std::vector<int> CivilianRadioDb::filter(const CivilianFilter& filter) const {
    std::vector<int> idx;
    idx.reserve(stations_.size());
    const std::string q = trimCopy(filter.query);
    for (int i = 0; i < static_cast<int>(stations_.size()); ++i) {
        const auto& s = stations_[static_cast<size_t>(i)];
        if (filter.country == "UK" && s.country != "UK") continue;
        if (filter.country == "US" && s.country != "US") continue;
        if (filter.country == "Europe" && !isEuropeCountry(s.country)) continue;
        if (filter.country != "All" && filter.country != "UK" && filter.country != "US" &&
            filter.country != "Europe" && s.country != filter.country) {
            continue;
        }
        if (filter.band == "FM" && s.band != "FM") continue;
        if (filter.band == "AM" && s.band != "AM/MW" && s.band != "LW") continue;
        if (filter.band == "DAB" && s.band != "DAB") continue;
        if (!q.empty()) {
            char freq[32];
            if (s.band == "FM" || s.band == "DAB") {
                std::snprintf(freq, sizeof(freq), "%.3f", s.freqKhz / 1000.0);
            } else {
                std::snprintf(freq, sizeof(freq), "%d", s.freqKhz);
            }
            const bool hit = containsFold(s.station, q) || containsFold(s.region, q) || containsFold(s.rdsPs, q) ||
                             containsFold(s.ensemble, q) || containsFold(s.site, q) || containsFold(s.dabBlock, q) ||
                             containsFold(freq, q) || containsFold(std::to_string(s.freqKhz), q);
            if (!hit) continue;
        }
        if (filter.nearMe) {
            if (!s.hasCoord) continue;
            if (distanceKm(filter.lat, filter.lon, s.lat, s.lon) > filter.radiusKm) continue;
        }
        idx.push_back(i);
    }
    if (filter.nearMe) {
        std::sort(idx.begin(), idx.end(), [&](int a, int b) {
            const auto& sa = stations_[static_cast<size_t>(a)];
            const auto& sb = stations_[static_cast<size_t>(b)];
            return distanceKm(filter.lat, filter.lon, sa.lat, sa.lon) <
                   distanceKm(filter.lat, filter.lon, sb.lat, sb.lon);
        });
    }
    return idx;
}

DabMultiplexInfo CivilianRadioDb::lookupEnsemble(const std::string& eid) const {
    DabMultiplexInfo info;
    if (eid.empty()) return info;
    const std::string want = lowerCopy(eid);
    for (const auto& s : stations_) {
        if (s.band != "DAB" || s.dabEid.empty()) continue;
        if (lowerCopy(s.dabEid) != want) continue;
        info.eid = s.dabEid;
        info.ensemble = s.ensemble;
        info.area = s.region;
        info.block = s.dabBlock;
        return info;
    }
    return info;
}

CivilianImportResult CivilianRadioDb::importFile(const std::filesystem::path& path) {
    CivilianImportResult result;
    std::vector<CivilianStation> rows;
    const auto ext = lowerCopy(path.extension().string());
    bool ok = false;
    if (ext == ".json") ok = loadJson(path, rows);
    else ok = loadNormalizedCsv(path, rows, false);
    if (!ok) {
        result.message = "Could not read station file";
        return result;
    }
    for (auto& s : rows) {
        if (s.source.empty()) s.source = "Import";
    }
    ensureDir(userDir_);
    const auto dest = userDir_ / (ext == ".json" ? "imported.json" : "imported.csv");
    std::error_code ec;
    std::filesystem::copy_file(path, dest, std::filesystem::copy_options::overwrite_existing, ec);
    imported_.insert(imported_.end(), rows.begin(), rows.end());
    stations_.insert(stations_.end(), rows.begin(), rows.end());
    result.ok = true;
    result.added = static_cast<int>(rows.size());
    result.message = "Imported " + std::to_string(result.added) + " stations";
    return result;
}

void CivilianRadioDb::startSync() {
    if (syncRunning_.load()) return;
    if (syncThread_.joinable()) syncThread_.join();
    syncRunning_ = true;
    syncDone_ = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        syncStatus_.running = true;
        syncStatus_.ok = false;
        syncStatus_.message = "Syncing Ofcom, RadioDNS and RTR…";
    }
    syncThread_ = std::thread([this] { syncWorker(); });
}

void CivilianRadioDb::syncWorker() {
    ensureDir(userDir_);
    struct Target {
        const char* url;
        const char* file;
        bool latin1;
    };
    const Target targets[] = {
        {"https://www.ofcom.org.uk/siteassets/resources/documents/spectrum/tv-transmitter-guidance/tech-parameters/txparamsvhf.csv",
         "txparamsvhf.csv", true},
        {"https://www.ofcom.org.uk/siteassets/resources/documents/spectrum/tv-transmitter-guidance/tech-parameters/txparamsmf.csv",
         "txparamsmf.csv", true},
        {"https://www.ofcom.org.uk/siteassets/resources/documents/spectrum/tv-transmitter-guidance/tech-parameters/txparamsdab.csv",
         "txparamsdab.csv", true},
        {"https://www.radiodns.uk/multiplexes.json", "multiplexes.json", false},
        {"https://www.radiodns.uk/services.json", "services.json", false},
        {"https://data.rtr.at/api/v1/tables/m-freqbuch.csv", "m-freqbuch.csv", false},
    };
    int okCount = 0;
    std::string errors;
    for (const auto& t : targets) {
        const HttpResponse resp = httpGet(t.url, 40);
        if (!resp.ok || resp.body.size() < 32 || resp.body.find("<html") != std::string::npos ||
            resp.body.find("<HTML") != std::string::npos) {
            if (!errors.empty()) errors += "; ";
            errors += std::string(t.file) + " failed";
            if (!resp.error.empty()) errors += " (" + resp.error + ")";
            else if (resp.status) errors += " (HTTP " + std::to_string(resp.status) + ")";
            continue;
        }
        if (!writeBody(userDir_ / t.file, resp.body)) {
            if (!errors.empty()) errors += "; ";
            errors += std::string(t.file) + " write failed";
            continue;
        }
        ++okCount;
    }
    syncError_ = errors;
    {
        std::lock_guard<std::mutex> lock(mu_);
        syncStatus_.running = false;
        syncStatus_.ok = okCount > 0;
        syncStatus_.message = okCount > 0 ? (errors.empty() ? "Downloads finished" : "Partial download: " + errors)
                                          : (errors.empty() ? "Online sync failed" : "Online sync failed: " + errors);
    }
    syncDone_ = true;
    syncRunning_ = false;
}

bool CivilianRadioDb::ingestSyncedSources() {
    std::vector<CivilianStation> next = stations_;
    // Drop previously synced UK/Austria rows from the live table; keep bundled
    // US, Swiss, curated and imported rows, then append freshly parsed sources.
    next.erase(std::remove_if(next.begin(), next.end(),
                              [](const CivilianStation& s) {
                                  return s.source == "Ofcom" || s.source == "RTR" || s.source == "RadioDNS";
                              }),
               next.end());

    const auto vhf = readFileBytes(userDir_ / "txparamsvhf.csv");
    const auto mf = readFileBytes(userDir_ / "txparamsmf.csv");
    const auto dab = readFileBytes(userDir_ / "txparamsdab.csv");
    bool any = false;
    if (!vhf.empty()) {
        auto rows = parseOfcomFm(vhf);
        next.insert(next.end(), rows.begin(), rows.end());
        any = any || !rows.empty();
    }
    if (!mf.empty()) {
        auto rows = parseOfcomAm(mf);
        next.insert(next.end(), rows.begin(), rows.end());
        any = any || !rows.empty();
    }
    if (!dab.empty()) {
        auto rows = parseOfcomDab(dab);
        next.insert(next.end(), rows.begin(), rows.end());
        any = any || !rows.empty();
    }
    // Keep the manual BBC Radio 4 LW entries if the refresh replaced Ofcom rows.
    if (!vhf.empty() || !mf.empty() || !dab.empty()) {
        for (const auto& s : stations_) {
            if (s.band == "LW" && s.station == "BBC Radio 4") next.push_back(s);
        }
    }

    const auto rtrPath = userDir_ / "m-freqbuch.csv";
    if (std::filesystem::exists(rtrPath)) {
        // RTR refresh is stored for the next bundled rebuild. Parse FM rows here
        // so the tab updates without rerunning the generator.
        std::ifstream in(rtrPath);
        std::string line;
        if (std::getline(in, line)) {
            auto header = splitCsvLine(line);
            auto col = [&](const char* name) {
                for (size_t i = 0; i < header.size(); ++i) {
                    if (header[i] == name) return static_cast<int>(i);
                }
                return -1;
            };
            const int iType = col("programm_typ");
            const int iName = col("programm_liste");
            const int iSite = col("funkst_name");
            const int iRegion = col("gebiet_name");
            const int iFreq = col("funkst_frequenz");
            const int iChan = col("funkst_channel");
            const int iRds = col("funkst_rds");
            while (std::getline(in, line)) {
                auto cells = splitCsvLine(line);
                auto at = [&](int i) {
                    return i >= 0 && i < static_cast<int>(cells.size()) ? cells[static_cast<size_t>(i)] : "";
                };
                const std::string kind = at(iType);
                if (kind != "Analoger Hörfunk" && kind != "Digitaler Hörfunk") continue;
                CivilianStation s;
                s.country = "Austria";
                s.region = at(iRegion);
                s.station = at(iName);
                s.site = at(iSite);
                s.rdsPs = at(iRds);
                s.source = "RTR";
                try {
                    s.freqKhz = static_cast<int>(std::lround(std::stod(at(iFreq)) * 1000.0));
                } catch (...) {
                    continue;
                }
                if (kind == "Digitaler Hörfunk") {
                    s.band = "DAB";
                    s.dabBlock = at(iChan);
                    s.ensemble = at(iSite);
                } else {
                    s.band = "FM";
                }
                if (!s.station.empty() && s.freqKhz > 0) {
                    next.push_back(std::move(s));
                    any = true;
                }
            }
        }
    }

    if (!any) return false;
    stations_ = std::move(next);
    // Persist the merged table so the next launch stays offline-fast.
    std::ofstream out(userDir_ / "stations.csv");
    if (out) {
        out << "country,region,station,band,freq_khz,dab_block,dab_eid,ensemble,rds_ps,site,lat,lon,source\n";
        for (const auto& s : stations_) {
            auto q = [](const std::string& v) {
                if (v.find_first_of(",\"") == std::string::npos) return v;
                std::string o = "\"";
                for (char c : v) {
                    if (c == '"') o += "\"\"";
                    else o.push_back(c);
                }
                o.push_back('"');
                return o;
            };
            out << q(s.country) << ',' << q(s.region) << ',' << q(s.station) << ',' << q(s.band) << ',' << s.freqKhz
                << ',' << q(s.dabBlock) << ',' << q(s.dabEid) << ',' << q(s.ensemble) << ',' << q(s.rdsPs) << ','
                << q(s.site) << ',' << (s.hasCoord ? std::to_string(s.lat) : "") << ','
                << (s.hasCoord ? std::to_string(s.lon) : "") << ',' << q(s.source) << '\n';
        }
    }
    return true;
}

void CivilianRadioDb::pollSync() {
    if (!syncDone_.load()) return;
    if (syncThread_.joinable()) syncThread_.join();
    syncDone_ = false;
    bool downloaded = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        downloaded = syncStatus_.ok;
    }
    if (downloaded && ingestSyncedSources()) {
        std::lock_guard<std::mutex> lock(mu_);
        syncStatus_.ok = true;
        syncStatus_.stationCount = static_cast<int>(stations_.size());
        if (syncError_.empty()) syncStatus_.message = "Online sync complete";
        else syncStatus_.message = "Online sync partial: " + syncError_;
    } else if (downloaded) {
        std::lock_guard<std::mutex> lock(mu_);
        syncStatus_.ok = false;
        syncStatus_.message = "Downloaded files could not be parsed";
    }
}

CivilianSyncStatus CivilianRadioDb::syncStatus() const {
    std::lock_guard<std::mutex> lock(mu_);
    return syncStatus_;
}

}  // namespace nesdr
