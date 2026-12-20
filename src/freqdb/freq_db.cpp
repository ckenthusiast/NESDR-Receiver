#include "freqdb/freq_db.hpp"

#include "freqdb/http_get.hpp"
#include "scanner/signal_class.hpp"
#include "util/paths.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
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

std::string lowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimCopy(std::string s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) s.erase(s.begin());
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) s.pop_back();
    return s;
}

bool validUtf8(const std::string& in) {
    for (size_t i = 0; i < in.size();) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        if (c < 0x80) {
            ++i;
            continue;
        }
        size_t need = 0;
        if ((c & 0xE0) == 0xC0) need = 1;
        else if ((c & 0xF0) == 0xE0) need = 2;
        else if ((c & 0xF8) == 0xF0) need = 3;
        else return false;
        if (i + need >= in.size()) return false;
        for (size_t k = 1; k <= need; ++k) {
            if ((static_cast<unsigned char>(in[i + k]) & 0xC0) != 0x80) return false;
        }
        i += need + 1;
    }
    return true;
}

std::vector<std::string> splitSemi(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : line) {
        if (c == ';') {
            out.push_back(cur);
            cur.clear();
        } else if (c != '\r') {
            cur.push_back(c);
        }
    }
    out.push_back(cur);
    return out;
}

std::vector<std::string> splitCsv(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '"') {
            if (quoted && i + 1 < line.size() && line[i + 1] == '"') {
                cur.push_back('"');
                ++i;
            } else {
                quoted = !quoted;
            }
        } else if (c == ',' && !quoted) {
            out.push_back(cur);
            cur.clear();
        } else if (c != '\r') {
            cur.push_back(c);
        }
    }
    out.push_back(cur);
    return out;
}

bool parseNumber(const std::string& s, double& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    out = std::strtod(s.c_str(), &end);
    return end && end != s.c_str();
}

int parseHhmm(const std::string& s) {
    if (s.size() < 4) return -1;
    for (int i = 0; i < 4; ++i) {
        if (!std::isdigit(static_cast<unsigned char>(s[static_cast<size_t>(i)]))) return -1;
    }
    const int hh = (s[0] - '0') * 10 + (s[1] - '0');
    const int mm = (s[2] - '0') * 10 + (s[3] - '0');
    if (hh > 24 || mm > 59) return -1;
    return hh * 100 + mm;
}

int dayIndex(const std::string& token) {
    const std::string t = lowerCopy(trimCopy(token));
    if (t == "su" || t == "sun") return 0;
    if (t == "mo" || t == "mon") return 1;
    if (t == "tu" || t == "tue") return 2;
    if (t == "we" || t == "wed") return 3;
    if (t == "th" || t == "thu") return 4;
    if (t == "fr" || t == "fri") return 5;
    if (t == "sa" || t == "sat") return 6;
    return -1;
}

bool dayTokenMatches(const std::string& token, int weekdaySun0) {
    std::string t = trimCopy(token);
    if (t.empty()) return true;
    const auto dot = t.find('.');
    if (dot != std::string::npos) t = t.substr(dot + 1);
    const std::string low = lowerCopy(t);
    if (low == "irr" || low == "alt" || low == "daily") return true;
    if (low.size() == 4 && dayIndex(low.substr(0, 2)) >= 0 && dayIndex(low.substr(2, 2)) >= 0) {
        return weekdaySun0 == dayIndex(low.substr(0, 2)) || weekdaySun0 == dayIndex(low.substr(2, 2));
    }
    const auto dash = t.find('-');
    if (dash != std::string::npos) {
        const int a = dayIndex(t.substr(0, dash));
        const int b = dayIndex(t.substr(dash + 1));
        if (a < 0 || b < 0) return true;
        if (a <= b) return weekdaySun0 >= a && weekdaySun0 <= b;
        return weekdaySun0 >= a || weekdaySun0 <= b;
    }
    const int d = dayIndex(t);
    return d < 0 ? true : d == weekdaySun0;
}

bool daysMatch(const std::string& days, int weekdaySun0) {
    const std::string d = trimCopy(days);
    if (d.empty()) return true;
    std::string cur;
    for (size_t i = 0; i <= d.size(); ++i) {
        if (i == d.size() || d[i] == ',') {
            if (dayTokenMatches(cur, weekdaySun0)) return true;
            cur.clear();
        } else {
            cur.push_back(d[i]);
        }
    }
    return false;
}

std::string readFileBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

nlohmann::json entryJson(const FreqEntry& e) {
    return {{"id", e.id},
            {"label", e.label},
            {"category", e.category},
            {"region", e.region},
            {"description", e.description},
            {"notes", e.notes},
            {"recommended_mode", e.recommendedMode},
            {"recommended_bandwidth_hz", e.recommendedBandwidthHz},
            {"recommended_decoder", e.recommendedDecoder},
            {"frequency_hz", e.frequencyHz},
            {"start_hz", e.startHz},
            {"end_hz", e.endHz},
            {"tolerance_hz", e.toleranceHz},
            {"range", e.range}};
}

FreqEntry entryFromJson(const nlohmann::json& j, FreqLayer layer) {
    FreqEntry e;
    e.layer = layer;
    e.id = j.value("id", "");
    e.label = j.value("label", "");
    e.category = j.value("category", "Utility");
    e.region = j.value("region", "Global");
    e.description = j.value("description", "");
    e.notes = j.value("notes", "");
    e.recommendedMode = j.value("recommended_mode", j.value("mode", ""));
    e.recommendedBandwidthHz = j.value("recommended_bandwidth_hz", 0.0f);
    e.recommendedDecoder = j.value("recommended_decoder", "");
    e.frequencyHz = j.value("frequency_hz", 0.0);
    e.startHz = j.value("start_hz", 0.0);
    e.endHz = j.value("end_hz", 0.0);
    e.toleranceHz = j.value("tolerance_hz", 2500.0);
    e.range = j.value("range", e.startHz > 0.0 && e.endHz > e.startHz && e.frequencyHz <= 0.0);
    if (e.range && e.frequencyHz <= 0.0) e.frequencyHz = 0.5 * (e.startHz + e.endHz);
    if (!e.range && e.frequencyHz <= 0.0 && e.startHz > 0.0) e.frequencyHz = e.startHz;
    return e;
}

int layerRank(FreqLayer layer) {
    switch (layer) {
        case FreqLayer::User: return 0;
        case FreqLayer::Spot: return 1;
        case FreqLayer::Imported: return 2;
        case FreqLayer::Eibi: return 3;
        case FreqLayer::Allocation: return 4;
    }
    return 5;
}

std::string makeUserId() {
    static int seq = 0;
    return "user-" + std::to_string(static_cast<long long>(std::time(nullptr))) + "-" + std::to_string(++seq);
}

std::tm utcNow() {
    const std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    return tm;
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

}  // namespace

std::string freqLayerName(FreqLayer layer) {
    switch (layer) {
        case FreqLayer::User: return "User";
        case FreqLayer::Spot: return "Spot";
        case FreqLayer::Imported: return "Imported";
        case FreqLayer::Eibi: return "EiBi";
        case FreqLayer::Allocation: return "Allocation";
    }
    return "Allocation";
}

bool FreqLookup::onAirNow() const {
    for (const auto& m : matches) {
        if (m.onAirNow) return true;
    }
    return false;
}

std::string FreqLookup::headline() const {
    if (const FreqEntry* b = best()) return b->label;
    return "Unknown frequency";
}

std::string FreqLookup::explanation() const {
    if (const FreqEntry* b = best()) {
        if (!b->description.empty()) return b->description;
        if (!b->notes.empty()) return b->notes;
    }
    return "No database entry matches this frequency yet. You can add a custom label and a plain-English note.";
}

FrequencyDatabase::FrequencyDatabase() {
    bundledDir_ = findBundledDir();
    userDir_ = defaultUserDir();
}

FrequencyDatabase::~FrequencyDatabase() {
    if (syncThread_.joinable()) syncThread_.join();
}

void FrequencyDatabase::setBundledDir(std::filesystem::path dir) { bundledDir_ = std::move(dir); }

void FrequencyDatabase::setUserDir(std::filesystem::path dir) {
    userDir_ = std::move(dir);
    ensureDir(userDir_);
}

std::filesystem::path FrequencyDatabase::defaultUserDir() {
    auto dir = configDir() / "freqdb";
    ensureDir(dir);
    return dir;
}

std::filesystem::path FrequencyDatabase::findBundledDir() {
    namespace fs = std::filesystem;
#ifdef NESDR_FREQDB_DIR
    {
        const fs::path compiled = NESDR_FREQDB_DIR;
        if (fs::exists(compiled / "allocations.json")) return compiled;
    }
#endif
    const fs::path exe = exeDir();
    const fs::path candidates[] = {
        exe / "freqdb",
        exe / ".." / "assets" / "freqdb",
        fs::path("assets/freqdb"),
        fs::path("freqdb"),
        fs::path("../assets/freqdb"),
    };
    for (const auto& p : candidates) {
        std::error_code ec;
        if (fs::exists(p / "allocations.json", ec)) return p;
    }
    return fs::path("assets/freqdb");
}

std::filesystem::path FrequencyDatabase::userLabelsPath() const { return userDir_ / "user_labels.json"; }
std::filesystem::path FrequencyDatabase::eibiCachePath() const { return userDir_ / "eibi_latest.csv"; }
std::filesystem::path FrequencyDatabase::importedPath() const { return userDir_ / "imported.json"; }

bool FrequencyDatabase::regionVisible(const std::string& entryRegion, Region active) {
    const std::string r = lowerCopy(entryRegion);
    if (r.empty() || r == "global" || r == "all") return true;
    if (active == Region::All) return true;
    const bool uk = r.find("uk") != std::string::npos || r.find("eu") != std::string::npos;
    const bool us = r.find("us") != std::string::npos || r.find("na") != std::string::npos;
    if (active == Region::UkEu) return uk || (!uk && !us);
    if (active == Region::UsNa) return us || (!uk && !us);
    return true;
}

bool FrequencyDatabase::eibiOnAir(const std::string& timeUtc, const std::string& days, int utcHhmm, int weekdaySun0) {
    if (!daysMatch(days, weekdaySun0)) return false;
    const auto dash = timeUtc.find('-');
    if (dash == std::string::npos) return false;
    const int start = parseHhmm(timeUtc.substr(0, dash));
    const int end = parseHhmm(timeUtc.substr(dash + 1));
    if (start < 0 || end < 0) return false;
    if (start == end) return true;
    if (start < end) return utcHhmm >= start && utcHhmm < end;
    return utcHhmm >= start || utcHhmm < end;
}

std::string FrequencyDatabase::latin1ToUtf8(const std::string& raw) {
    if (validUtf8(raw)) return raw;
    std::string out;
    out.reserve(raw.size() * 2);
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

int FrequencyDatabase::utcHhmmNow() {
    const std::tm tm = utcNow();
    return tm.tm_hour * 100 + tm.tm_min;
}

int FrequencyDatabase::utcWeekdaySun0Now() { return utcNow().tm_wday; }

bool FrequencyDatabase::loadAllocations(const std::filesystem::path& path) {
    const std::string raw = readFileBytes(path);
    if (raw.empty()) return false;
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(latin1ToUtf8(raw));
    } catch (const std::exception&) {
        return false;
    }
    const auto& arr = j.contains("allocations") ? j["allocations"] : j;
    if (!arr.is_array()) return false;
    allocations_.clear();
    for (const auto& item : arr) {
        FreqEntry e = entryFromJson(item, FreqLayer::Allocation);
        e.range = true;
        if (e.endHz <= e.startHz) continue;
        e.frequencyHz = 0.5 * (e.startHz + e.endHz);
        allocations_.push_back(std::move(e));
    }
    return !allocations_.empty();
}

bool FrequencyDatabase::loadSpots(const std::filesystem::path& path) {
    const std::string raw = readFileBytes(path);
    if (raw.empty()) return false;
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(latin1ToUtf8(raw));
    } catch (const std::exception&) {
        return false;
    }
    const auto& arr = j.contains("spots") ? j["spots"] : j;
    if (!arr.is_array()) return false;
    spots_.clear();
    for (const auto& item : arr) {
        FreqEntry e = entryFromJson(item, FreqLayer::Spot);
        e.range = false;
        if (e.frequencyHz <= 0.0) continue;
        if (e.toleranceHz <= 0.0) e.toleranceHz = 2500.0;
        spots_.push_back(std::move(e));
    }
    return !spots_.empty();
}

bool FrequencyDatabase::loadEibiText(const std::string& text, bool replaceExisting) {
    const std::string utf = latin1ToUtf8(text);
    std::istringstream in(utf);
    std::string line;
    std::vector<FreqEntry> parsed;
    int lineNo = 0;
    while (std::getline(in, line)) {
        ++lineNo;
        line = trimCopy(line);
        if (line.empty()) continue;
        auto parts = splitSemi(line);
        if (parts.size() < 5) continue;
        double khz = 0.0;
        if (!parseNumber(trimCopy(parts[0]), khz)) continue;
        FreqEntry e;
        e.layer = FreqLayer::Eibi;
        e.frequencyHz = khz * 1000.0;
        e.toleranceHz = 1500.0;
        e.schedule = trimCopy(parts[1]);
        e.days = parts.size() > 2 ? trimCopy(parts[2]) : "";
        e.itu = parts.size() > 3 ? trimCopy(parts[3]) : "";
        e.label = parts.size() > 4 ? trimCopy(parts[4]) : "EiBi station";
        e.language = parts.size() > 5 ? trimCopy(parts[5]) : "";
        e.target = parts.size() > 6 ? trimCopy(parts[6]) : "";
        e.notes = parts.size() > 7 ? trimCopy(parts[7]) : "";
        e.category = e.frequencyHz < 30000000.0 ? "Broadcast" : "Utility";
        e.region = "Global";
        e.recommendedMode = e.frequencyHz < 30000000.0 ? "AM" : "USB";
        e.recommendedBandwidthHz = e.frequencyHz < 30000000.0 ? 6000.0f : 2700.0f;
        e.id = "eibi-" + std::to_string(lineNo) + "-" + parts[0];
        std::ostringstream desc;
        desc << e.label << " is listed in the EiBi shortwave and utility schedule on "
             << (e.frequencyHz / 1000.0) << " kHz";
        if (!e.schedule.empty()) desc << ", " << e.schedule << " UTC";
        if (!e.days.empty()) desc << " (" << e.days << ")";
        desc << ".";
        if (!e.language.empty()) desc << " Language: " << e.language << ".";
        if (!e.target.empty()) desc << " Target area: " << e.target << ".";
        if (!e.itu.empty()) desc << " ITU country code: " << e.itu << ".";
        if (!e.notes.empty()) desc << " Notes: " << e.notes << ".";
        desc << " Shortwave broadcast stations usually sound like AM speech or music, and reception changes with the time of day.";
        e.description = desc.str();
        parsed.push_back(std::move(e));
    }
    if (parsed.empty()) return false;
    std::lock_guard<std::mutex> lock(mu_);
    if (replaceExisting) eibi_ = std::move(parsed);
    else eibi_.insert(eibi_.end(), parsed.begin(), parsed.end());
    return true;
}

bool FrequencyDatabase::loadEibiFile(const std::filesystem::path& path, bool replaceExisting) {
    const std::string raw = readFileBytes(path);
    if (raw.empty()) return false;
    return loadEibiText(raw, replaceExisting);
}

bool FrequencyDatabase::loadUserLabels() {
    users_.clear();
    const auto path = userLabelsPath();
    if (!std::filesystem::exists(path)) return true;
    const std::string raw = readFileBytes(path);
    if (raw.empty()) return true;
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(raw);
    } catch (const std::exception&) {
        return false;
    }
    const auto& arr = j.contains("labels") ? j["labels"] : j;
    if (!arr.is_array()) return false;
    for (const auto& item : arr) {
        FreqEntry e = entryFromJson(item, FreqLayer::User);
        if (e.id.empty()) e.id = makeUserId();
        users_.push_back(std::move(e));
    }
    return true;
}

bool FrequencyDatabase::saveUserLabels() const {
    ensureDir(userDir_);
    nlohmann::json j;
    j["labels"] = nlohmann::json::array();
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto& e : users_) j["labels"].push_back(entryJson(e));
    std::ofstream out(userLabelsPath());
    if (!out) return false;
    out << j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
    return true;
}

bool FrequencyDatabase::loadImported() {
    imported_.clear();
    const auto path = importedPath();
    if (!std::filesystem::exists(path)) return true;
    const std::string raw = readFileBytes(path);
    if (raw.empty()) return true;
    try {
        const auto j = nlohmann::json::parse(raw);
        const auto& arr = j.contains("entries") ? j["entries"] : j;
        if (!arr.is_array()) return false;
        for (const auto& item : arr) imported_.push_back(entryFromJson(item, FreqLayer::Imported));
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

bool FrequencyDatabase::saveImported() const {
    ensureDir(userDir_);
    nlohmann::json j;
    j["entries"] = nlohmann::json::array();
    for (const auto& e : imported_) j["entries"].push_back(entryJson(e));
    std::ofstream out(importedPath());
    if (!out) return false;
    out << j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
    return true;
}

bool FrequencyDatabase::load() {
    ensureDir(userDir_);
    if (bundledDir_.empty()) bundledDir_ = findBundledDir();
    const bool allocOk = loadAllocations(bundledDir_ / "allocations.json");
    const bool spotOk = loadSpots(bundledDir_ / "spot_frequencies.json");
    bool eibiOk = false;
    if (std::filesystem::exists(eibiCachePath())) eibiOk = loadEibiFile(eibiCachePath(), true);
    if (!eibiOk) eibiOk = loadEibiFile(bundledDir_ / "eibi_starter.csv", true);
    loadUserLabels();
    loadImported();
    std::lock_guard<std::mutex> lock(mu_);
    syncStatus_.stationCount = static_cast<int>(eibi_.size());
    syncStatus_.message = eibiOk ? "EiBi schedule loaded" : "EiBi schedule not loaded";
    return allocOk && spotOk;
}

FreqLookup FrequencyDatabase::lookup(double hz, Region region) const {
    return lookupAt(hz, region, utcHhmmNow(), utcWeekdaySun0Now());
}

FreqLookup FrequencyDatabase::lookupAt(double hz, Region region, int utcHhmm, int weekdaySun0) const {
    FreqLookup out;
    out.frequencyHz = hz;
    std::lock_guard<std::mutex> lock(mu_);

    auto considerSpot = [&](const FreqEntry& e) {
        if (!regionVisible(e.region, region)) return;
        if (e.range) {
            if (hz + 0.5 < e.startHz || hz - 0.5 > e.endHz) return;
        } else if (std::fabs(hz - e.frequencyHz) > std::max(1.0, e.toleranceHz)) {
            return;
        }
        out.matches.push_back(e);
    };

    for (const auto& e : users_) considerSpot(e);
    for (const auto& e : spots_) considerSpot(e);
    for (const auto& e : imported_) considerSpot(e);

    std::vector<FreqEntry> eibiHits;
    for (auto e : eibi_) {
        if (std::fabs(hz - e.frequencyHz) > e.toleranceHz) continue;
        e.onAirNow = eibiOnAir(e.schedule, e.days, utcHhmm, weekdaySun0);
        eibiHits.push_back(std::move(e));
    }
    std::stable_sort(eibiHits.begin(), eibiHits.end(), [](const FreqEntry& a, const FreqEntry& b) {
        if (a.onAirNow != b.onAirNow) return a.onAirNow && !b.onAirNow;
        return a.label < b.label;
    });
    for (auto& e : eibiHits) {
        if (e.onAirNow) out.matches.push_back(e);
    }
    // Keep nearby scheduled stations visible even when they are off air, after the live ones.
    for (auto& e : eibiHits) {
        if (!e.onAirNow) out.matches.push_back(e);
    }

    std::vector<FreqEntry> bands;
    for (const auto& e : allocations_) {
        if (!regionVisible(e.region, region)) continue;
        if (hz + 0.5 < e.startHz || hz - 0.5 > e.endHz) continue;
        bands.push_back(e);
    }
    std::stable_sort(bands.begin(), bands.end(), [](const FreqEntry& a, const FreqEntry& b) {
        return (a.endHz - a.startHz) < (b.endHz - b.startHz);
    });
    out.matches.insert(out.matches.end(), bands.begin(), bands.end());

    std::stable_sort(out.matches.begin(), out.matches.end(), [](const FreqEntry& a, const FreqEntry& b) {
        if (layerRank(a.layer) != layerRank(b.layer)) return layerRank(a.layer) < layerRank(b.layer);
        if (a.layer == FreqLayer::Eibi && a.onAirNow != b.onAirNow) return a.onAirNow && !b.onAirNow;
        if (a.layer == FreqLayer::Allocation) return (a.endHz - a.startHz) < (b.endHz - b.startHz);
        return false;
    });
    return out;
}

std::vector<FreqEntry> FrequencyDatabase::allocations() const {
    std::lock_guard<std::mutex> lock(mu_);
    return allocations_;
}
std::vector<FreqEntry> FrequencyDatabase::spots() const {
    std::lock_guard<std::mutex> lock(mu_);
    return spots_;
}
std::vector<FreqEntry> FrequencyDatabase::eibiStations() const {
    std::lock_guard<std::mutex> lock(mu_);
    auto rows = eibi_;
    const int hhmm = utcHhmmNow();
    const int day = utcWeekdaySun0Now();
    for (auto& e : rows) e.onAirNow = eibiOnAir(e.schedule, e.days, hhmm, day);
    return rows;
}
std::vector<FreqEntry> FrequencyDatabase::userLabels() const {
    std::lock_guard<std::mutex> lock(mu_);
    return users_;
}
std::vector<FreqEntry> FrequencyDatabase::imported() const {
    std::lock_guard<std::mutex> lock(mu_);
    return imported_;
}

std::vector<FreqEntry> FrequencyDatabase::browserRows(Region region, bool onAirOnly) const {
    std::vector<FreqEntry> rows;
    auto add = [&](std::vector<FreqEntry> src) {
        for (auto& e : src) {
            if (!regionVisible(e.region, region) && e.layer != FreqLayer::Eibi && e.layer != FreqLayer::User) continue;
            if (onAirOnly && !e.onAirNow) continue;
            rows.push_back(std::move(e));
        }
    };
    add(userLabels());
    add(spots());
    add(imported());
    add(eibiStations());
    add(allocations());
    return rows;
}

bool FrequencyDatabase::upsertUserLabel(FreqEntry entry) {
    entry.layer = FreqLayer::User;
    if (entry.id.empty()) entry.id = makeUserId();
    if (entry.region.empty()) entry.region = "Global";
    if (entry.category.empty()) entry.category = "Utility";
    if (!entry.range && entry.frequencyHz <= 0.0 && entry.startHz > 0.0) entry.frequencyHz = entry.startHz;
    if (entry.range && entry.frequencyHz <= 0.0) entry.frequencyHz = 0.5 * (entry.startHz + entry.endHz);
    if (entry.toleranceHz <= 0.0) entry.toleranceHz = 2500.0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        bool found = false;
        for (auto& e : users_) {
            if (e.id == entry.id) {
                e = entry;
                found = true;
                break;
            }
        }
        if (!found) users_.push_back(entry);
    }
    return saveUserLabels();
}

bool FrequencyDatabase::removeUserLabel(const std::string& id) {
    {
        std::lock_guard<std::mutex> lock(mu_);
        users_.erase(std::remove_if(users_.begin(), users_.end(), [&](const FreqEntry& e) { return e.id == id; }),
                     users_.end());
    }
    return saveUserLabels();
}

ImportResult FrequencyDatabase::importFile(const std::filesystem::path& path) {
    ImportResult r;
    const std::string raw = readFileBytes(path);
    if (raw.empty()) {
        r.message = "Could not read " + path.string();
        return r;
    }
    const std::string ext = lowerCopy(path.extension().string());
    const std::string text = latin1ToUtf8(raw);
    if (ext == ".json" || (!text.empty() && (text.front() == '{' || text.front() == '['))) {
        try {
            const auto j = nlohmann::json::parse(text);
            const nlohmann::json* arr = &j;
            if (j.is_object()) {
                if (j.contains("spots")) arr = &j["spots"];
                else if (j.contains("labels")) arr = &j["labels"];
                else if (j.contains("entries")) arr = &j["entries"];
                else if (j.contains("allocations")) arr = &j["allocations"];
            }
            if (!arr->is_array()) {
                r.message = "JSON import needs an array of entries";
                return r;
            }
            int added = 0;
            {
                std::lock_guard<std::mutex> lock(mu_);
                for (const auto& item : *arr) {
                    FreqEntry e = entryFromJson(item, FreqLayer::Imported);
                    if (e.label.empty()) continue;
                    if (e.id.empty()) e.id = "imp-" + std::to_string(imported_.size() + 1);
                    imported_.push_back(std::move(e));
                    ++added;
                }
            }
            saveImported();
            r.ok = added > 0;
            r.added = added;
            r.message = "Imported " + std::to_string(added) + " JSON entries";
            return r;
        } catch (const std::exception& ex) {
            r.message = std::string("JSON import failed: ") + ex.what();
            return r;
        }
    }

    // EiBi uses semicolons. Generic lists use commas.
    const bool eibi = text.find(';') != std::string::npos;
    if (eibi || text.find("freq_khz") != std::string::npos) {
        if (!loadEibiText(text, false)) {
            r.message = "EiBi CSV did not contain any stations";
            return r;
        }
        std::ofstream out(userDir_ / "eibi_imported.csv", std::ios::binary);
        out << text;
        r.ok = true;
        r.added = static_cast<int>(eibiStations().size());
        r.message = "Imported EiBi schedule";
        return r;
    }

    std::istringstream in(text);
    std::string line;
    int added = 0;
    bool header = true;
    double unitHz = 1.0e6;
    while (std::getline(in, line)) {
        auto cols = splitCsv(line);
        if (cols.empty()) continue;
        if (header) {
            header = false;
            const std::string h = lowerCopy(cols[0]);
            if (h.find("freq") != std::string::npos) {
                if (h.find("khz") != std::string::npos) unitHz = 1.0e3;
                else if (h.find("hz") != std::string::npos && h.find("mhz") == std::string::npos) unitHz = 1.0;
                continue;
            }
        }
        double freq = 0.0;
        if (!parseNumber(trimCopy(cols[0]), freq)) continue;
        FreqEntry e;
        e.layer = FreqLayer::Imported;
        e.frequencyHz = freq * unitHz;
        e.label = cols.size() > 1 ? trimCopy(cols[1]) : "Imported";
        e.category = cols.size() > 2 ? trimCopy(cols[2]) : "Utility";
        e.recommendedMode = cols.size() > 3 ? trimCopy(cols[3]) : "";
        e.description = cols.size() > 4 ? trimCopy(cols[4]) : e.label;
        e.region = cols.size() > 5 ? trimCopy(cols[5]) : "Global";
        e.toleranceHz = 2500.0;
        e.id = "imp-" + std::to_string(imported_.size() + added + 1);
        std::lock_guard<std::mutex> lock(mu_);
        imported_.push_back(std::move(e));
        ++added;
    }
    saveImported();
    r.ok = added > 0;
    r.added = added;
    r.message = added > 0 ? ("Imported " + std::to_string(added) + " CSV rows") : "No CSV rows imported";
    return r;
}

std::string FrequencyDatabase::fallbackSeasonCsv() {
    const std::tm tm = utcNow();
    const int year = (tm.tm_year + 1900) % 100;
    // EiBi seasons: A is the northern summer schedule, B is the winter schedule.
    const bool summer = tm.tm_mon > 2 && tm.tm_mon < 9;
    char buf[80];
    std::snprintf(buf, sizeof(buf), "http://www.eibispace.de/dx/sked-%c%02d.csv", summer ? 'a' : 'b', year);
    return buf;
}

std::string FrequencyDatabase::discoverEibiCsvUrl(std::string& error) {
    const HttpResponse home = httpGet("http://www.eibispace.de/", 25);
    if (home.ok) {
        const std::string& html = home.body;
        const auto pos = html.find("sked-");
        if (pos != std::string::npos) {
            size_t start = pos;
            while (start > 0 && html[start - 1] != '"' && html[start - 1] != '\'' && html[start - 1] != ' ' &&
                   html[start - 1] != '>') {
                --start;
            }
            size_t end = html.find(".csv", pos);
            if (end != std::string::npos) {
                end += 4;
                std::string link = html.substr(start, end - start);
                if (link.rfind("http", 0) == 0) return link;
                if (!link.empty() && link.front() == '/') return "http://www.eibispace.de" + link;
                return "http://www.eibispace.de/" + link;
            }
        }
    } else {
        error = home.error.empty() ? "Could not read the EiBi homepage" : home.error;
    }
    return fallbackSeasonCsv();
}

void FrequencyDatabase::startEibiSync() {
    if (syncRunning_.load()) return;
    if (syncThread_.joinable()) syncThread_.join();
    {
        std::lock_guard<std::mutex> lock(mu_);
        syncStatus_.running = true;
        syncStatus_.ok = false;
        syncStatus_.message = "Syncing EiBi online...";
    }
    syncDone_ = false;
    syncRunning_ = true;
    syncThread_ = std::thread([this] { syncWorker(); });
}

void FrequencyDatabase::syncWorker() {
    std::string error;
    const std::string url = discoverEibiCsvUrl(error);
    const HttpResponse csv = httpGet(url, 40);
    syncUrl_ = url;
    if (csv.ok) {
        syncBody_ = csv.body;
        syncError_.clear();
        ensureDir(userDir_);
        std::ofstream out(eibiCachePath(), std::ios::binary);
        out << csv.body;
    } else {
        syncBody_.clear();
        syncError_ = csv.error.empty() ? error : csv.error;
        if (syncError_.empty()) syncError_ = "EiBi download failed";
    }
    syncRunning_ = false;
    syncDone_ = true;
}

void FrequencyDatabase::pollEibiSync() {
    if (!syncDone_.load()) return;
    syncDone_ = false;
    if (syncThread_.joinable()) syncThread_.join();
    if (!syncBody_.empty() && loadEibiText(syncBody_, true)) {
        std::lock_guard<std::mutex> lock(mu_);
        syncStatus_.running = false;
        syncStatus_.ok = true;
        syncStatus_.sourceUrl = syncUrl_;
        syncStatus_.stationCount = static_cast<int>(eibi_.size());
        syncStatus_.message = "EiBi sync complete: " + std::to_string(syncStatus_.stationCount) + " stations";
        syncBody_.clear();
    } else {
        std::lock_guard<std::mutex> lock(mu_);
        syncStatus_.running = false;
        syncStatus_.ok = false;
        syncStatus_.sourceUrl = syncUrl_;
        syncStatus_.message = syncError_.empty() ? "EiBi sync failed" : ("EiBi sync failed: " + syncError_);
    }
}

EibiSyncStatus FrequencyDatabase::eibiStatus() const {
    std::lock_guard<std::mutex> lock(mu_);
    EibiSyncStatus s = syncStatus_;
    s.running = syncRunning_.load() || s.running;
    return s;
}

void FrequencyDatabase::enrich(ScanSignal& signal, Region region) const {
    const FreqLookup hit = lookup(signal.frequencyHz, region);
    if (const FreqEntry* best = hit.best()) {
        signal.dbLabel = best->label;
        signal.dbDescription = best->description;
        signal.dbCategory = best->category;
        if (signal.channelName.empty()) signal.channelName = best->label;
    }
}

void enrichScanSignal(ScanSignal& signal, const FrequencyDatabase& db, Region region) {
    db.enrich(signal, region);
}

}  // namespace nesdr
