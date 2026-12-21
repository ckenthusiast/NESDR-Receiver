#include "gui/main_window.hpp"

#include "radio/band_plan.hpp"
#include "util/paths.hpp"

#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace nesdr {
namespace {

struct CityPreset {
    const char* name;
    float lat;
    float lon;
};

const CityPreset kCities[] = {
    {"London", 51.5074f, -0.1278f},     {"Manchester", 53.4808f, -2.2426f}, {"Birmingham", 52.4862f, -1.8904f},
    {"Glasgow", 55.8642f, -4.2518f},    {"New York", 40.7128f, -74.0060f},  {"Los Angeles", 34.0522f, -118.2437f},
    {"Chicago", 41.8781f, -87.6298f},   {"Paris", 48.8566f, 2.3522f},       {"Berlin", 52.5200f, 13.4050f},
    {"Madrid", 40.4168f, -3.7038f},     {"Rome", 41.9028f, 12.4964f},       {"Vienna", 48.2082f, 16.3738f},
    {"Zurich", 47.3769f, 8.5417f},      {"Dublin", 53.3498f, -6.2603f},     {"Amsterdam", 52.3676f, 4.9041f},
};

}  // namespace

void MainWindow::refreshCivilianFilter() {
    CivilianFilter f;
    f.country = civCountry_;
    f.band = civBand_;
    f.query = civQuery_;
    f.nearMe = civNearMe_;
    f.lat = civLat_;
    f.lon = civLon_;
    f.radiusKm = civRadiusKm_;
    char key[256];
    std::snprintf(key, sizeof(key), "%s|%s|%s|%d|%.4f|%.4f|%.1f|%d", civCountry_.c_str(), civBand_.c_str(), civQuery_,
                  civNearMe_ ? 1 : 0, civLat_, civLon_, civRadiusKm_, static_cast<int>(civilian_.stations().size()));
    if (civFilterKey_ == key) return;
    civFilterKey_ = key;
    civRows_ = civilian_.filter(f);
    if (demoV5_ && civCountry_ == "All" && civQuery_[0] == 0) {
        // Keep the first screen mixed so UK, US and European rows are visible together.
        std::vector<int> uk, us, eu, mixed;
        for (int idx : civRows_) {
            const auto& s = civilian_.stations()[static_cast<size_t>(idx)];
            if (s.country == "UK") uk.push_back(idx);
            else if (s.country == "US") us.push_back(idx);
            else eu.push_back(idx);
        }
        const size_t n = std::max(uk.size(), std::max(us.size(), eu.size()));
        mixed.reserve(civRows_.size());
        for (size_t i = 0; i < n; ++i) {
            if (i < uk.size()) mixed.push_back(uk[i]);
            if (i < us.size()) mixed.push_back(us[i]);
            if (i < eu.size()) mixed.push_back(eu[i]);
        }
        civRows_.swap(mixed);
    }
}

void MainWindow::tuneCivilian(const CivilianStation& station) {
    if (station.band == "DAB") {
        setWorkspace(Workspace::Dab);
        if (!station.dabBlock.empty()) dab_.tuneBlock(station.dabBlock);
        if (!station.station.empty()) dab_.playService(station.station);
        return;
    }
    if (workspace_ == Workspace::Dab) setWorkspace(Workspace::Fm);
    const double hz = static_cast<double>(station.freqKhz) * 1000.0;
    auto cfg = radio_.demod();
    if (station.band == "FM") {
        cfg.mode = DemodMode::WFM;
        cfg.bandwidthHz = defaultBandwidth(DemodMode::WFM);
        const bool us = station.country == "US";
        cfg.deemphasisUs = us ? 75.0f : 50.0f;
        radio_.setRegion(us ? Region::UsNa : Region::UkEu);
        if (radio_.directSampling() != DirectSampling::Disabled) radio_.setDirectSampling(DirectSampling::Disabled);
    } else {
        cfg.mode = DemodMode::AM;
        cfg.bandwidthHz = defaultBandwidth(DemodMode::AM);
        if (hz < 24.0e6) radio_.setDirectSampling(DirectSampling::QBranch);
    }
    // Civilian FM and AM/MW/LW are broadcast listening, not squelched voice channels.
    cfg.squelchEnabled = false;
    radio_.setDemod(cfg);
    radio_.setVfo(hz, true);
}

void MainWindow::drawCivilianTab() {
    refreshCivilianFilter();
    const auto sync = civilian_.syncStatus();
    ImGui::Text("Civilian Radio   %d stations   loaded in %.0f ms", static_cast<int>(civilian_.stations().size()),
                civilian_.lastLoadMs());
    ImGui::SameLine();
    if (sync.running) ImGui::TextDisabled("Syncing…");
    else if (ImGui::Button("Sync Online")) civilian_.startSync();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220);
    ImGui::InputText("##civimport", civImportPath_, sizeof(civImportPath_));
    ImGui::SameLine();
    if (ImGui::Button("Import Custom CSV/JSON")) {
        const auto result = civilian_.importFile(civImportPath_);
        civStatus_ = result.message;
        civFilterKey_.clear();
    }
    if (!civStatus_.empty()) ImGui::TextWrapped("%s", civStatus_.c_str());
    else ImGui::TextDisabled("%s", sync.message.c_str());

    ImGui::SetNextItemWidth(180);
    const char* countryPreview = civCountry_ == "Europe" ? "Europe (All)" : civCountry_.c_str();
    if (ImGui::BeginCombo("Country", countryPreview)) {
        const char* base[] = {"All", "UK", "US", "Europe"};
        const char* baseLabel[] = {"All", "UK", "US", "Europe (All)"};
        for (int i = 0; i < 4; ++i) {
            ImGui::PushID(i);
            if (ImGui::Selectable(baseLabel[i], civCountry_ == base[i])) civCountry_ = base[i];
            ImGui::PopID();
        }
        const auto countries = civilian_.countries();
        for (int countryIndex = 0; countryIndex < static_cast<int>(countries.size()); ++countryIndex) {
            const auto& c = countries[static_cast<size_t>(countryIndex)];
            if (c == "UK" || c == "US") continue;
            ImGui::PushID(countryIndex);
            ImGui::PushID(c.c_str());
            if (ImGui::Selectable(c.c_str(), civCountry_ == c)) civCountry_ = c;
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    const char* bands[] = {"All", "FM", "AM", "DAB"};
    const char* bandLabels[] = {"All", "FM", "AM / MW / LW", "DAB / DAB+"};
    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        const bool on = civBand_ == bands[i];
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.66f, 1));
        if (ImGui::Button(bandLabels[i])) civBand_ = bands[i];
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(240);
    ImGui::InputTextWithHint("##civsearch", "Search station, city, RDS, ensemble", civQuery_, sizeof(civQuery_));

    ImGui::Checkbox("Near Me", &civNearMe_);
    if (civNearMe_) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(160);
        if (ImGui::BeginCombo("City", kCities[std::clamp(civCity_, 0, 14)].name)) {
            for (int i = 0; i < 15; ++i) {
                ImGui::PushID(i);
                if (ImGui::Selectable(kCities[i].name, civCity_ == i)) {
                    civCity_ = i;
                    civLat_ = kCities[i].lat;
                    civLon_ = kCities[i].lon;
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90);
        ImGui::InputFloat("Lat", &civLat_, 0, 0, "%.4f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90);
        ImGui::InputFloat("Lon", &civLon_, 0, 0, "%.4f");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(120);
        ImGui::SliderFloat("Radius km", &civRadiusKm_, 5.0f, 400.0f, "%.0f");
    }

    int uk = 0, us = 0, eu = 0;
    for (int idx : civRows_) {
        const auto& s = civilian_.stations()[static_cast<size_t>(idx)];
        if (s.country == "UK") ++uk;
        else if (s.country == "US") ++us;
        else ++eu;
    }
    ImGui::Text("Showing %d    UK %d    US %d    Europe %d", static_cast<int>(civRows_.size()), uk, us, eu);

    const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY |
                                  ImGuiTableFlags_Resizable;
    if (ImGui::BeginTable("civtable", 8, flags, ImVec2(0, 0))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Station");
        ImGui::TableSetupColumn("Country");
        ImGui::TableSetupColumn("Region");
        ImGui::TableSetupColumn("Band");
        ImGui::TableSetupColumn("Frequency");
        ImGui::TableSetupColumn("Ensemble / RDS");
        ImGui::TableSetupColumn("Tune", ImGuiTableColumnFlags_WidthFixed, 64);
        ImGui::TableSetupColumn("Save", ImGuiTableColumnFlags_WidthFixed, 52);
        ImGui::TableHeadersRow();

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(civRows_.size()));
        while (clipper.Step()) {
            for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
                const auto& s = civilian_.stations()[static_cast<size_t>(civRows_[static_cast<size_t>(row)])];
                ImGui::PushID(row);
                ImGui::PushID(civRows_[static_cast<size_t>(row)]);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(s.station.c_str());
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(s.country.c_str());
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(s.region.c_str());
                ImGui::TableSetColumnIndex(3);
                ImGui::TextUnformatted(s.band.c_str());
                ImGui::TableSetColumnIndex(4);
                if (s.band == "DAB") ImGui::Text("%s  %.3f", s.dabBlock.c_str(), s.freqKhz / 1000.0);
                else if (s.band == "FM") ImGui::Text("%.1f MHz", s.freqKhz / 1000.0);
                else ImGui::Text("%d kHz", s.freqKhz);
                ImGui::TableSetColumnIndex(5);
                if (s.band == "DAB") ImGui::TextUnformatted(s.ensemble.c_str());
                else ImGui::TextUnformatted(s.rdsPs.c_str());
                ImGui::TableSetColumnIndex(6);
                if (ImGui::SmallButton("Tune")) tuneCivilian(s);
                ImGui::TableSetColumnIndex(7);
                if (ImGui::SmallButton("★ Save")) {
                    Bookmark b;
                    b.name = s.station;
                    b.frequencyHz = static_cast<double>(s.freqKhz) * 1000.0;
                    b.mode = s.band == "FM" ? DemodMode::WFM : DemodMode::AM;
                    b.bandwidthHz = defaultBandwidth(b.mode);
                    b.group = s.band == "DAB" ? "DAB" : "Civilian Radio";
                    b.notes = s.country + " " + s.region;
                    b.favourite = true;
                    radio_.bookmarks().add(b);
                    radio_.bookmarks().save(bookmarksPath());
                }
                ImGui::PopID();
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
}

}  // namespace nesdr
