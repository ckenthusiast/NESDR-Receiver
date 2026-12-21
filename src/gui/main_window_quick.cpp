#include "gui/main_window.hpp"

#include "imgui.h"

#include <cstdio>

namespace nesdr {

void MainWindow::logQuickListFinds() {
    auto remember = [&](const QuickEntry& entry) {
        const std::string key = std::string(quickKindLabel(entry.kind)) + "|" + entry.channel + "|" + entry.name + "|" +
                                std::to_string(entry.serviceId) + "|" +
                                std::to_string(static_cast<long long>(entry.frequencyHz));
        if (!quickLogged_.insert(key).second) return;
        quickList_.upsert(entry);
    };

    const bool dabScanning = dab_.active() && dab_.status().scanning && radio_.hardwareConnected();
    if (dabScanning && !dabScanLogged_) quickLogged_.clear();
    dabScanLogged_ = dabScanning;
    if (dabScanning) {
        const auto st = dab_.status();
        auto logService = [&](const std::string& block, const std::string& ensemble, double hz, const DabServiceInfo& svc) {
            if (svc.label.empty()) return;
            QuickEntry entry;
            entry.kind = svc.codec == "DAB+" ? QuickKind::DabPlus : QuickKind::Dab;
            entry.name = svc.label;
            entry.channel = block;
            entry.ensemble = ensemble;
            entry.frequencyHz = hz;
            entry.serviceId = svc.serviceId;
            entry.signalDb = st.signalDb;
            entry.snrDb = st.snrDb;
            remember(entry);
        };
        for (const auto& svc : st.services) logService(st.block, st.ensemble, st.frequencyHz, svc);
        for (const auto& hit : dab_.scanHits()) {
            for (const auto& svc : hit.services) logService(hit.block, hit.ensemble, hit.frequencyHz, svc);
        }
    }

    const bool dvbtScanning = dvbt_.active() && dvbt_.status().scanning && drivers_.frontendPresent();
    if (dvbtScanning && !dvbtScanLogged_) quickLogged_.clear();
    dvbtScanLogged_ = dvbtScanning;
    if (dvbtScanning) {
        const auto st = dvbt_.status();
        for (const auto& svc : dvbt_.services()) {
            if (svc.name.empty()) continue;
            QuickEntry entry;
            entry.kind = QuickKind::Dvbt;
            entry.name = svc.name;
            entry.channel = svc.multiplex.empty() ? ("Ch " + std::to_string(svc.channel)) : svc.multiplex;
            entry.frequencyHz = svc.frequencyHz;
            entry.serviceId = svc.serviceId;
            entry.videoPid = svc.videoPid;
            entry.audioPid = svc.audioPid;
            entry.lcn = svc.lcn;
            entry.signalDb = st.signalDb;
            entry.snrDb = st.snrDb;
            remember(entry);
        }
    }

    const bool analogScanning = analog_.active() && analog_.scanning() && radio_.hardwareConnected();
    if (analogScanning && !analogScanLogged_) quickLogged_.clear();
    analogScanLogged_ = analogScanning;
    if (analogScanning) {
        const auto controls = analog_.controls();
        for (const auto& hit : analog_.scanHits()) {
            if (hit.name.empty()) continue;
            QuickEntry entry;
            entry.kind = QuickKind::AnalogTv;
            entry.name = hit.name;
            entry.channel = hit.name;
            entry.standard = controls.standard == AnalogStandard::Ntsc ? "NTSC" : "PAL";
            entry.frequencyHz = hit.visionHz;
            entry.signalDb = hit.syncScore * 40.0f - 40.0f;
            entry.snrDb = hit.syncScore * 30.0f;
            remember(entry);
        }
    }
}

void MainWindow::activateQuickEntry(const QuickEntry& entry) {
    if (explorerOwnsDongle()) return;
    pendingQuick_ = entry;
    quickTunePending_ = true;
    if (quickKindIsDab(entry.kind)) {
        if (workspace_ != Workspace::Dab) setWorkspace(Workspace::Dab);
        else if (sdrDriverHeld()) requestSdrDriver();
        applyPendingQuickTune();
        return;
    }
    if (entry.kind == QuickKind::Dvbt) {
        const bool alreadyDvbt = workspace_ == Workspace::Tv && tvMode_ == 0;
        tvMode_ = 0;
        if (!alreadyDvbt) {
            if (workspace_ == Workspace::Tv) enterDvbtMode();
            else setWorkspace(Workspace::Tv);
        } else if (!drivers_.frontendPresent()) {
            requestDvbDriver();
        }
        applyPendingQuickTune();
        return;
    }
    const bool alreadyAnalog = workspace_ == Workspace::Tv && tvMode_ == 1;
    tvMode_ = 1;
    if (!alreadyAnalog) {
        if (workspace_ == Workspace::Tv) enterAnalogMode();
        else setWorkspace(Workspace::Tv);
    }
    applyPendingQuickTune();
}

void MainWindow::applyPendingQuickTune() {
    if (!quickTunePending_) return;
    if (drivers_.switching() || sdrSwitchPending_ || dvbtSwitchPending_) return;
    const QuickEntry entry = pendingQuick_;
    if (quickKindIsDab(entry.kind)) {
        if (!radio_.hardwareConnected()) return;
        if (!dab_.active()) enterDabTab();
        if (!entry.channel.empty() && dab_.status().block != entry.channel) dab_.tuneBlock(entry.channel);
        dab_.tick();
        const auto st = dab_.status();
        bool ready = entry.serviceId == 0;
        for (const auto& svc : st.services) {
            if ((entry.serviceId != 0 && svc.serviceId == entry.serviceId) || svc.label == entry.name) ready = true;
        }
        if (!ready) return;
        if (entry.serviceId != 0) dab_.playServiceId(entry.serviceId);
        else if (!entry.name.empty()) dab_.playService(entry.name);
        quickTunePending_ = false;
        return;
    }
    if (entry.kind == QuickKind::Dvbt) {
        if (!drivers_.frontendPresent()) return;
        if (!dvbt_.active()) {
            tvMode_ = 0;
            enterDvbtMode();
        }
        if (!dvbt_.play(entry.name)) return;
        quickTunePending_ = false;
        return;
    }
    if (!radio_.hardwareConnected()) return;
    if (!analog_.active()) {
        tvMode_ = 1;
        enterAnalogMode();
    }
    if (entry.frequencyHz > 0.0) analog_.tune(entry.frequencyHz);
    quickTunePending_ = false;
}

void MainWindow::drawQuickList() {
    const auto rows = quickList_.filtered(quickFilter_ == 1 ? QuickFilter::Dab
                                          : quickFilter_ == 2 ? QuickFilter::Tv
                                                              : QuickFilter::All);
    ImGui::Text("DAB & TV Quick List  %d", static_cast<int>(quickList_.size()));
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) quickList_.clear();

    const char* chips[] = {"All", "DAB", "TV"};
    for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        const bool on = quickFilter_ == i;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.66f, 1));
        if (ImGui::SmallButton(chips[i])) quickFilter_ = i;
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
    }

    ImGui::BeginChild("quick_rows", ImVec2(0, 0), false);
    if (rows.empty()) ImGui::TextDisabled("Scan DAB or TV to fill this list");
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& entry = rows[i];
        ImGui::PushID(static_cast<int>(i));
        ImVec4 pill(0.25f, 0.55f, 0.38f, 1.0f);
        if (entry.kind == QuickKind::DabPlus) pill = ImVec4(0.20f, 0.48f, 0.66f, 1.0f);
        if (entry.kind == QuickKind::Dvbt) pill = ImVec4(0.62f, 0.42f, 0.18f, 1.0f);
        if (entry.kind == QuickKind::AnalogTv) pill = ImVec4(0.55f, 0.32f, 0.48f, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, pill);
        ImGui::SmallButton(quickKindLabel(entry.kind));
        ImGui::PopStyleColor();
        ImGui::SameLine();
        char label[192];
        if (entry.lcn > 0) {
            std::snprintf(label, sizeof(label), "%s   %d   %.3f", entry.name.c_str(), entry.lcn,
                          entry.frequencyHz / 1e6);
        } else if (!entry.channel.empty()) {
            std::snprintf(label, sizeof(label), "%s   %s   %.3f", entry.name.c_str(), entry.channel.c_str(),
                          entry.frequencyHz / 1e6);
        } else {
            std::snprintf(label, sizeof(label), "%s   %.3f", entry.name.c_str(), entry.frequencyHz / 1e6);
        }
        if (ImGui::Selectable(label, false, 0, ImVec2(ImGui::GetContentRegionAvail().x - 28.0f, 0))) {
            // Map the filtered row back to the stored entry by identity fields.
            activateQuickEntry(entry);
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x")) {
            const auto& all = quickList_.entries();
            for (size_t n = 0; n < all.size(); ++n) {
                if (all[n].kind == entry.kind && all[n].name == entry.name && all[n].channel == entry.channel &&
                    all[n].serviceId == entry.serviceId) {
                    quickList_.removeAt(n);
                    break;
                }
            }
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

}  // namespace nesdr
