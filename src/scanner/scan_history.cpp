#include "scanner/scan_history.hpp"

#include "decode/messages.hpp"
#include "util/paths.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <stdexcept>

namespace nesdr {
namespace {

std::string utf8Safe(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size();) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        if (c < 0x80) {
            if (c == '\t' || c >= 32) out.push_back(static_cast<char>(c));
            ++i;
            continue;
        }
        // Drop truncated or illegal sequences so a noisy decoder cannot abort JSON save.
        size_t need = 0;
        if ((c & 0xE0) == 0xC0) need = 1;
        else if ((c & 0xF0) == 0xE0) need = 2;
        else if ((c & 0xF8) == 0xF0) need = 3;
        if (need == 0 || i + need >= in.size()) {
            out.push_back('?');
            ++i;
            continue;
        }
        bool ok = true;
        for (size_t k = 1; k <= need; ++k) {
            const unsigned char cc = static_cast<unsigned char>(in[i + k]);
            if ((cc & 0xC0) != 0x80) ok = false;
        }
        if (!ok) {
            out.push_back('?');
            ++i;
            continue;
        }
        out.append(in, i, need + 1);
        i += need + 1;
    }
    return out;
}

nlohmann::json signalJson(const ScanSignal& s) {
    return {{"firstSeen", utf8Safe(s.firstSeen)},
            {"lastSeen", utf8Safe(s.lastSeen)},
            {"hitCount", s.hitCount},
            {"frequencyHz", s.frequencyHz},
            {"wavelength", utf8Safe(s.wavelength)},
            {"bandName", utf8Safe(s.bandName)},
            {"channelName", utf8Safe(s.channelName)},
            {"peakDbfs", s.peakDbfs},
            {"sUnit", utf8Safe(s.sUnit)},
            {"snrDb", s.snrDb},
            {"bandwidthHz", s.bandwidthHz},
            {"mode", demodModeName(s.mode)},
            {"category", utf8Safe(s.category)},
            {"decoded", utf8Safe(s.decoded)},
            {"dbLabel", utf8Safe(s.dbLabel)},
            {"dbDescription", utf8Safe(s.dbDescription)},
            {"dbCategory", utf8Safe(s.dbCategory)}};
}

bool readJsonFile(const std::filesystem::path& path, nlohmann::json& j) {
    std::ifstream in(path);
    if (!in) return false;
    try {
        in >> j;
    } catch (const std::exception&) {
        return false;
    }
    return j.is_object() || j.is_array();
}

DemodMode modeFromName(const std::string& n) {
    if (n == "WFM") return DemodMode::WFM;
    if (n == "AM") return DemodMode::AM;
    if (n == "USB") return DemodMode::USB;
    if (n == "LSB") return DemodMode::LSB;
    if (n == "CW") return DemodMode::CW;
    return DemodMode::NFM;
}

ScanSignal signalFromJson(const nlohmann::json& j) {
    ScanSignal s;
    s.firstSeen = j.value("firstSeen", "");
    s.lastSeen = j.value("lastSeen", "");
    s.hitCount = j.value("hitCount", 1);
    s.frequencyHz = j.value("frequencyHz", 0.0);
    s.wavelength = j.value("wavelength", "");
    s.bandName = j.value("bandName", "");
    s.channelName = j.value("channelName", "");
    s.peakDbfs = j.value("peakDbfs", -120.0f);
    s.sUnit = j.value("sUnit", "");
    s.snrDb = j.value("snrDb", 0.0f);
    s.bandwidthHz = j.value("bandwidthHz", 0.0f);
    s.mode = modeFromName(j.value("mode", "NFM"));
    s.category = j.value("category", "Unknown");
    s.decoded = j.value("decoded", "");
    s.dbLabel = j.value("dbLabel", "");
    s.dbDescription = j.value("dbDescription", "");
    s.dbCategory = j.value("dbCategory", "");
    return s;
}

bool sameSignal(const ScanSignal& a, const ScanSignal& b) {
    return std::fabs(a.frequencyHz - b.frequencyHz) < 1500.0;
}

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

}  // namespace

std::filesystem::path defaultScansDir() {
    auto dir = configDir() / "scans";
    ensureDir(dir);
    return dir;
}

ScanHistoryStore::ScanHistoryStore(std::filesystem::path dir) {
    setDirectory(dir.empty() ? defaultScansDir() : std::move(dir));
    load();
}

void ScanHistoryStore::setDirectory(std::filesystem::path dir) {
    dir_ = std::move(dir);
    ensureDir(dir_);
}

bool ScanHistoryStore::load() {
    master_.clear();
    sessions_.clear();
    const auto masterPath = dir_ / "master.json";
    if (std::filesystem::exists(masterPath)) {
        nlohmann::json j;
        if (readJsonFile(masterPath, j) && j.contains("signals") && j["signals"].is_array()) {
            for (const auto& item : j["signals"]) master_.push_back(signalFromJson(item));
        }
    }
    std::error_code ec;
    for (const auto& ent : std::filesystem::directory_iterator(dir_, ec)) {
        const auto name = ent.path().filename().string();
        if (name.rfind("session-", 0) != 0 || ent.path().extension() != ".json") continue;
        nlohmann::json j;
        if (!readJsonFile(ent.path(), j)) continue;
        ScanSession s;
        s.id = j.value("id", name);
        s.started = j.value("started", "");
        s.ended = j.value("ended", "");
        s.kind = j.value("kind", "");
        s.region = j.value("region", "");
        if (j.contains("signals")) {
            for (const auto& item : j["signals"]) s.signals.push_back(signalFromJson(item));
        }
        sessions_.push_back(std::move(s));
    }
    std::sort(sessions_.begin(), sessions_.end(),
              [](const ScanSession& a, const ScanSession& b) { return a.started > b.started; });
    return true;
}

void ScanHistoryStore::saveMaster() const {
    nlohmann::json j;
    j["signals"] = nlohmann::json::array();
    for (const auto& s : master_) j["signals"].push_back(signalJson(s));
    std::ofstream out(dir_ / "master.json");
    out << j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
}

void ScanHistoryStore::saveSession(const ScanSession& session) const {
    nlohmann::json j;
    j["id"] = session.id;
    j["started"] = session.started;
    j["ended"] = session.ended;
    j["kind"] = session.kind;
    j["region"] = session.region;
    j["signals"] = nlohmann::json::array();
    for (const auto& s : session.signals) j["signals"].push_back(signalJson(s));
    std::ofstream out(dir_ / ("session-" + session.id + ".json"));
    out << j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
}

void ScanHistoryStore::mergeMaster(const ScanSignal& signal) {
    for (auto& e : master_) {
        if (!sameSignal(e, signal)) continue;
        e.lastSeen = signal.lastSeen;
        e.hitCount += signal.hitCount;
        if (signal.peakDbfs > e.peakDbfs) {
            e.peakDbfs = signal.peakDbfs;
            e.sUnit = signal.sUnit;
        }
        if (signal.snrDb > e.snrDb) e.snrDb = signal.snrDb;
        if (!signal.decoded.empty()) e.decoded = signal.decoded;
        if (!signal.category.empty()) e.category = signal.category;
        if (!signal.channelName.empty()) e.channelName = signal.channelName;
        if (!signal.dbLabel.empty()) e.dbLabel = signal.dbLabel;
        if (!signal.dbDescription.empty()) e.dbDescription = signal.dbDescription;
        if (!signal.dbCategory.empty()) e.dbCategory = signal.dbCategory;
        saveMaster();
        return;
    }
    master_.push_back(signal);
    saveMaster();
}

ScanSession ScanHistoryStore::beginSession(const std::string& kind, const std::string& region) {
    ScanSession s;
    s.started = nowTimestamp();
    s.id = s.started;
    for (char& c : s.id) {
        if (c == ' ' || c == ':') c = '-';
    }
    s.kind = kind;
    s.region = region;
    return s;
}

void ScanHistoryStore::record(ScanSession& session, ScanSignal signal) {
    if (signal.firstSeen.empty()) signal.firstSeen = nowTimestamp();
    signal.lastSeen = signal.firstSeen;
    if (signal.wavelength.empty()) signal.wavelength = wavelengthLabel(signal.frequencyHz);
    if (signal.sUnit.empty()) signal.sUnit = sUnitLabel(signal.peakDbfs);
    if (signal.category.empty()) {
        signal.category = contentCategory(signal.frequencyHz, signal.mode, signal.bandName, signal.decoded);
    }
    bool merged = false;
    for (auto& e : session.signals) {
        if (!sameSignal(e, signal)) continue;
        e.lastSeen = signal.lastSeen;
        e.hitCount += 1;
        if (signal.peakDbfs > e.peakDbfs) {
            e.peakDbfs = signal.peakDbfs;
            e.sUnit = signal.sUnit;
        }
        if (signal.snrDb > e.snrDb) e.snrDb = signal.snrDb;
        if (!signal.decoded.empty()) e.decoded = signal.decoded;
        if (!signal.dbLabel.empty()) e.dbLabel = signal.dbLabel;
        if (!signal.dbDescription.empty()) e.dbDescription = signal.dbDescription;
        if (!signal.dbCategory.empty()) e.dbCategory = signal.dbCategory;
        merged = true;
        signal = e;
        break;
    }
    if (!merged) session.signals.push_back(signal);
    mergeMaster(signal);
    saveSession(session);
}

void ScanHistoryStore::finishSession(ScanSession& session) {
    session.ended = nowTimestamp();
    saveSession(session);
    sessions_.erase(std::remove_if(sessions_.begin(), sessions_.end(),
                                   [&](const ScanSession& s) { return s.id == session.id; }),
                    sessions_.end());
    sessions_.insert(sessions_.begin(), session);
}

std::vector<ScanSignal> ScanHistoryStore::master() const { return master_; }

std::vector<ScanSession> ScanHistoryStore::sessions() const { return sessions_; }

std::vector<ScanSignal> ScanHistoryStore::sorted(std::vector<ScanSignal> in, ScanSort sort) {
    std::sort(in.begin(), in.end(), [&](const ScanSignal& a, const ScanSignal& b) {
        switch (sort) {
            case ScanSort::Strength:
                if (a.peakDbfs != b.peakDbfs) return a.peakDbfs > b.peakDbfs;
                return a.snrDb > b.snrDb;
            case ScanSort::Content:
                if (a.category != b.category) return a.category < b.category;
                return a.frequencyHz < b.frequencyHz;
            case ScanSort::Frequency:
                return a.frequencyHz < b.frequencyHz;
            case ScanSort::Band:
                if (a.bandName != b.bandName) return a.bandName < b.bandName;
                return a.frequencyHz < b.frequencyHz;
            case ScanSort::Hits:
                if (a.hitCount != b.hitCount) return a.hitCount > b.hitCount;
                return a.peakDbfs > b.peakDbfs;
            case ScanSort::Recent:
                return a.lastSeen > b.lastSeen;
        }
        return a.frequencyHz < b.frequencyHz;
    });
    return in;
}

std::vector<ScanSignal> ScanHistoryStore::filtered(const std::vector<ScanSignal>& in, const std::string& category,
                                                   const std::string& query) {
    const std::string q = lower(query);
    std::vector<ScanSignal> out;
    for (const auto& s : in) {
        if (!category.empty() && category != "All" && s.category != category) continue;
        if (!q.empty()) {
            const std::string blob = lower(s.wavelength + " " + s.bandName + " " + s.channelName + " " + s.category +
                                           " " + s.decoded + " " + s.dbLabel + " " + s.dbDescription + " " +
                                           std::to_string(s.frequencyHz / 1e6));
            if (blob.find(q) == std::string::npos) continue;
        }
        out.push_back(s);
    }
    return out;
}

bool ScanHistoryStore::exportCsv(const std::filesystem::path& path, const std::vector<ScanSignal>& signals) {
    std::ofstream out(path);
    if (!out) return false;
    out << "firstSeen,lastSeen,hits,frequencyHz,wavelength,band,channel,peakDbfs,sUnit,snrDb,bandwidthHz,mode,category,decoded\n";
    for (const auto& s : signals) {
        out << s.firstSeen << ',' << s.lastSeen << ',' << s.hitCount << ',' << s.frequencyHz << ',' << s.wavelength
            << ',' << s.bandName << ',' << s.channelName << ',' << s.peakDbfs << ',' << s.sUnit << ',' << s.snrDb << ','
            << s.bandwidthHz << ',' << demodModeName(s.mode) << ',' << s.category << ",\"" << s.decoded << "\"\n";
    }
    return true;
}

bool ScanHistoryStore::exportJson(const std::filesystem::path& path, const std::vector<ScanSignal>& signals) {
    nlohmann::json j;
    j["signals"] = nlohmann::json::array();
    for (const auto& s : signals) j["signals"].push_back(signalJson(s));
    std::ofstream out(path);
    if (!out) return false;
    out << j.dump(2, ' ', false, nlohmann::json::error_handler_t::replace);
    return true;
}

}  // namespace nesdr
