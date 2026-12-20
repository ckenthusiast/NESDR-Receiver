#include "tv/quick_list.hpp"

#include "util/paths.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>

namespace nesdr {
namespace {

int64_t nowUnix() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

bool retiredName(const std::string& name) {
    return name == "PSB1 BBC A" || name == "PSB2 D3&4" || name == "COM4 SDN";
}

QuickKind kindFromString(const std::string& text) {
    if (text == "DAB+") return QuickKind::DabPlus;
    if (text == "DVB-T") return QuickKind::Dvbt;
    if (text == "Analogue TV") return QuickKind::AnalogTv;
    return QuickKind::Dab;
}

}  // namespace

const char* quickKindLabel(QuickKind kind) {
    switch (kind) {
        case QuickKind::DabPlus: return "DAB+";
        case QuickKind::Dvbt: return "DVB-T";
        case QuickKind::AnalogTv: return "Analogue TV";
        case QuickKind::Dab:
        default: return "DAB";
    }
}

bool quickKindIsDab(QuickKind kind) { return kind == QuickKind::Dab || kind == QuickKind::DabPlus; }

bool quickKindIsTv(QuickKind kind) { return kind == QuickKind::Dvbt || kind == QuickKind::AnalogTv; }

void QuickList::setPath(std::filesystem::path path) { path_ = std::move(path); }

std::string QuickList::identity(const QuickEntry& entry) {
    if (quickKindIsDab(entry.kind)) {
        if (entry.serviceId != 0) return std::string("dab:") + entry.channel + ":" + std::to_string(entry.serviceId);
        return std::string("dab:") + entry.channel + ":" + entry.name;
    }
    if (entry.kind == QuickKind::Dvbt) {
        const long long hz = std::llround(entry.frequencyHz);
        return std::string("dvbt:") + std::to_string(hz) + ":" + std::to_string(entry.serviceId);
    }
    const long long rounded = std::llround(entry.frequencyHz / 1000.0) * 1000;
    return std::string("analog:") + std::to_string(rounded);
}

bool QuickList::load() {
    entries_.clear();
    if (path_.empty()) return false;
    std::ifstream in(path_);
    if (!in) return false;
    nlohmann::json j;
    try {
        in >> j;
    } catch (...) {
        return false;
    }
    if (!j.contains("entries") || !j["entries"].is_array()) return false;
    for (const auto& item : j["entries"]) {
        QuickEntry entry;
        entry.kind = kindFromString(item.value("type", "DAB"));
        entry.name = item.value("name", "");
        entry.channel = item.value("channel", "");
        entry.ensemble = item.value("ensemble", "");
        entry.standard = item.value("standard", "");
        entry.frequencyHz = item.value("frequency_hz", 0.0);
        entry.serviceId = item.value("service_id", 0u);
        entry.videoPid = static_cast<uint16_t>(item.value("video_pid", 0));
        entry.audioPid = static_cast<uint16_t>(item.value("audio_pid", 0));
        entry.lcn = item.value("lcn", 0);
        entry.signalDb = item.value("signal_db", -120.0f);
        entry.snrDb = item.value("snr_db", 0.0f);
        entry.lastSeenUnix = item.value("last_seen", 0);
        if (entry.name.empty() || retiredName(entry.name) || retiredName(entry.channel)) continue;
        entries_.push_back(std::move(entry));
    }
    return true;
}

bool QuickList::save() const {
    if (path_.empty()) return false;
    ensureDir(path_.parent_path());
    nlohmann::json j;
    j["entries"] = nlohmann::json::array();
    for (const auto& entry : entries_) {
        j["entries"].push_back({{"type", quickKindLabel(entry.kind)},
                                {"name", entry.name},
                                {"channel", entry.channel},
                                {"ensemble", entry.ensemble},
                                {"standard", entry.standard},
                                {"frequency_hz", entry.frequencyHz},
                                {"service_id", entry.serviceId},
                                {"video_pid", entry.videoPid},
                                {"audio_pid", entry.audioPid},
                                {"lcn", entry.lcn},
                                {"signal_db", entry.signalDb},
                                {"snr_db", entry.snrDb},
                                {"last_seen", entry.lastSeenUnix}});
    }
    std::ofstream out(path_);
    if (!out) return false;
    out << j.dump(2);
    return true;
}

bool QuickList::importSavedScans(const std::filesystem::path& dabScan, const std::filesystem::path& dvbtChannels) {
    bool any = false;
    {
        std::ifstream in(dabScan);
        if (in) {
            try {
                nlohmann::json j;
                in >> j;
                if (j.is_array()) {
                    for (const auto& hit : j) {
                        const std::string block = hit.value("block", "");
                        const double hz = hit.value("frequency_hz", 0.0);
                        const std::string ensemble = hit.value("ensemble", "");
                        if (!hit.contains("services") || !hit["services"].is_array()) continue;
                        for (const auto& svc : hit["services"]) {
                            QuickEntry entry;
                            const std::string codec = svc.value("codec", "DAB");
                            entry.kind = codec == "DAB+" ? QuickKind::DabPlus : QuickKind::Dab;
                            entry.name = svc.value("label", "");
                            entry.channel = block;
                            entry.ensemble = ensemble;
                            entry.frequencyHz = hz;
                            entry.serviceId = svc.value("sid", 0u);
                            entry.lastSeenUnix = nowUnix();
                            if (entry.name.empty()) continue;
                            upsert(entry);
                            any = true;
                        }
                    }
                }
            } catch (...) {
            }
        }
    }
    {
        std::ifstream in(dvbtChannels);
        if (in) {
            try {
                nlohmann::json j;
                in >> j;
                if (j.contains("channels") && j["channels"].is_array()) {
                    for (const auto& item : j["channels"]) {
                        QuickEntry entry;
                        entry.kind = QuickKind::Dvbt;
                        entry.name = item.value("name", "");
                        entry.channel = item.value("multiplex", "");
                        entry.frequencyHz = item.value("frequency_hz", 0.0);
                        entry.serviceId = item.value("service_id", 0u);
                        entry.videoPid = static_cast<uint16_t>(item.value("video_pid", 0));
                        entry.audioPid = static_cast<uint16_t>(item.value("audio_pid", 0));
                        entry.lcn = item.value("lcn", 0);
                        entry.lastSeenUnix = nowUnix();
                        if (entry.name.empty() || retiredName(entry.name) || retiredName(entry.channel) ||
                            retiredName(item.value("provider", ""))) {
                            continue;
                        }
                        upsert(entry);
                        any = true;
                    }
                }
            } catch (...) {
            }
        }
    }
    if (any) save();
    return any;
}

void QuickList::upsert(QuickEntry entry) {
    if (entry.name.empty() || retiredName(entry.name) || retiredName(entry.channel)) return;
    if (entry.lastSeenUnix == 0) entry.lastSeenUnix = nowUnix();
    const std::string key = identity(entry);
    for (auto& existing : entries_) {
        if (identity(existing) != key) continue;
        existing.kind = entry.kind;
        existing.name = entry.name;
        existing.channel = entry.channel;
        if (!entry.ensemble.empty()) existing.ensemble = entry.ensemble;
        if (!entry.standard.empty()) existing.standard = entry.standard;
        existing.frequencyHz = entry.frequencyHz;
        existing.serviceId = entry.serviceId;
        if (entry.videoPid) existing.videoPid = entry.videoPid;
        if (entry.audioPid) existing.audioPid = entry.audioPid;
        if (entry.lcn) existing.lcn = entry.lcn;
        existing.signalDb = entry.signalDb;
        existing.snrDb = entry.snrDb;
        existing.lastSeenUnix = entry.lastSeenUnix;
        save();
        return;
    }
    entries_.push_back(std::move(entry));
    save();
}

bool QuickList::removeAt(size_t index) {
    if (index >= entries_.size()) return false;
    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(index));
    save();
    return true;
}

void QuickList::clear() {
    entries_.clear();
    save();
}

std::vector<QuickEntry> QuickList::filtered(QuickFilter filter) const {
    if (filter == QuickFilter::All) return entries_;
    std::vector<QuickEntry> out;
    for (const auto& entry : entries_) {
        if (filter == QuickFilter::Dab && quickKindIsDab(entry.kind)) out.push_back(entry);
        if (filter == QuickFilter::Tv && quickKindIsTv(entry.kind)) out.push_back(entry);
    }
    return out;
}

}  // namespace nesdr
