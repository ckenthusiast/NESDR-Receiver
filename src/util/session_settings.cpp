#include "util/session_settings.hpp"

#include "util/paths.hpp"
#include "util/recording_name.hpp"

#include <nlohmann/json.hpp>

#include <fstream>

namespace nesdr {

std::filesystem::path sessionConfigPath() {
    return configDir() / "config.json";
}

bool loadSession(const std::filesystem::path& path, SessionSettings& out) {
    std::ifstream in(path);
    if (!in) return false;
    try {
        nlohmann::json j;
        in >> j;
        out.frequencyHz = j.value("frequency_hz", out.frequencyHz);
        out.mode = demodModeFromName(j.value("mode", std::string(demodModeName(out.mode))));
        out.bandwidthHz = j.value("bandwidth_hz", out.bandwidthHz);
        out.volume = j.value("volume", out.volume);
        out.squelchDb = j.value("squelch_db", out.squelchDb);
        out.squelchEnabled = j.value("squelch_enabled", out.squelchEnabled);
        out.mute = j.value("mute", out.mute);
        out.deemphasisUs = j.value("deemphasis_us", out.deemphasisUs);
        out.region = regionFromName(j.value("region", std::string(regionName(out.region))));
        out.bandId = j.value("band_id", out.bandId);
        out.sidebarTab = j.value("sidebar_tab", out.sidebarTab);
        if (j.contains("workspace") && j["workspace"].is_string()) {
            out.workspace = workspaceFromId(j.value("workspace", std::string("FM")));
        } else {
            out.workspace = workspaceFromLegacyTab(out.sidebarTab);
        }
        out.dabService = j.value("dab_service", out.dabService);
        out.tvChannel = j.value("tv_channel", out.tvChannel);
        out.cbPlan = j.value("cb_plan", out.cbPlan);
        out.cbChannel = j.value("cb_channel", out.cbChannel);
        out.cbMode = demodModeFromName(j.value("cb_mode", std::string(demodModeName(out.cbMode))));
        out.cbBandwidthHz = j.value("cb_bandwidth_hz", out.cbBandwidthHz);
        out.drawerOpen = j.value("drawer_open", out.drawerOpen);
        out.drawerTab = j.value("drawer_tab", out.drawerTab);
        out.drawerHeight = j.value("drawer_height", out.drawerHeight);
        out.sidebarWidth = j.value("sidebar_width", out.sidebarWidth);
        out.gainAuto = j.value("gain_auto", out.gainAuto);
        out.rtlAgc = j.value("rtl_agc", out.rtlAgc);
        out.gainDb = j.value("gain_db", out.gainDb);
        out.ppm = j.value("ppm", out.ppm);
        out.sampleRate = j.value("sample_rate", out.sampleRate);
        out.directSampling = static_cast<DirectSampling>(j.value("direct_sampling", static_cast<int>(out.directSampling)));
        out.offsetTuning = j.value("offset_tuning", out.offsetTuning);
        out.recordingsPath = j.value("recordings_path", out.recordingsPath);
        out.windowW = j.value("window_w", out.windowW);
        out.windowH = j.value("window_h", out.windowH);
        out.seekSnrDb = j.value("seek_snr_db", out.seekSnrDb);
        out.fftSize = j.value("fft_size", out.fftSize);
        out.lockouts.clear();
        if (j.contains("lockouts") && j["lockouts"].is_array()) {
            for (const auto& f : j["lockouts"]) out.lockouts.push_back(f.get<double>());
        }
        if (out.recordingsPath.empty()) out.recordingsPath = defaultRecordingsDir();
        return true;
    } catch (...) {
        return false;
    }
}

bool saveSession(const std::filesystem::path& path, const SessionSettings& s) {
    nlohmann::json j;
    j["frequency_hz"] = s.frequencyHz;
    j["mode"] = demodModeName(s.mode);
    j["bandwidth_hz"] = s.bandwidthHz;
    j["volume"] = s.volume;
    j["squelch_db"] = s.squelchDb;
    j["squelch_enabled"] = s.squelchEnabled;
    j["mute"] = s.mute;
    j["deemphasis_us"] = s.deemphasisUs;
    j["region"] = regionName(s.region);
    j["band_id"] = s.bandId;
    j["sidebar_tab"] = s.sidebarTab;
    j["workspace"] = workspaceId(s.workspace);
    j["dab_service"] = s.dabService;
    j["tv_channel"] = s.tvChannel;
    j["cb_plan"] = s.cbPlan;
    j["cb_channel"] = s.cbChannel;
    j["cb_mode"] = demodModeName(s.cbMode);
    j["cb_bandwidth_hz"] = s.cbBandwidthHz;
    j["drawer_open"] = s.drawerOpen;
    j["drawer_tab"] = s.drawerTab;
    j["drawer_height"] = s.drawerHeight;
    j["sidebar_width"] = s.sidebarWidth;
    j["gain_auto"] = s.gainAuto;
    j["rtl_agc"] = s.rtlAgc;
    j["gain_db"] = s.gainDb;
    j["ppm"] = s.ppm;
    j["sample_rate"] = s.sampleRate;
    j["direct_sampling"] = static_cast<int>(s.directSampling);
    j["offset_tuning"] = s.offsetTuning;
    j["recordings_path"] = s.recordingsPath.empty() ? defaultRecordingsDir() : s.recordingsPath;
    j["window_w"] = s.windowW;
    j["window_h"] = s.windowH;
    j["seek_snr_db"] = s.seekSnrDb;
    j["fft_size"] = s.fftSize;
    j["lockouts"] = s.lockouts;
    ensureDir(path.parent_path());
    std::ofstream out(path);
    if (!out) return false;
    out << j.dump(2);
    return true;
}

}  // namespace nesdr
