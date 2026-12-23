#include "gui/main_window.hpp"

#include "dab/dab_bands.hpp"
#include "freqdb/freq_db.hpp"
#include "radio/cb_channels.hpp"
#include "radio/ham_bands.hpp"
#include "record/audio_player.hpp"
#include "util/paths.hpp"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace nesdr {
namespace {

std::string lowerCopy(std::string text) {
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

bool matchesQuery(const std::string& text, const char* query) {
    if (!query || !query[0]) return true;
    return lowerCopy(text).find(lowerCopy(query)) != std::string::npos;
}

bool regionAllowsCountry(Region region, const std::string& country) {
    if (region == Region::All || country.empty()) return true;
    if (region == Region::UsNa) return country == "US" || country == "USA" || country == "United States";
    return country != "US" && country != "USA" && country != "United States";
}

struct StationRow {
    std::string name;
    std::string detail;
    double hz = 0.0;
    DemodMode mode = DemodMode::WFM;
    float bandwidthHz = 150000.0f;
    bool favourite = false;
};

}  // namespace

void MainWindow::noteDiagnostic(const std::string& line) {
    diagnosticLog_.push_back(line);
    if (diagnosticLog_.size() > 200) diagnosticLog_.erase(diagnosticLog_.begin());
}

bool MainWindow::ribbonButton(const char* label, Workspace workspace, int dotKind) {
    const bool active = workspace_ == workspace;
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0f);
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.14f, 0.28f, 0.36f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.18f, 0.34f, 0.44f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.16f, 0.32f, 0.42f, 1.0f));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.09f, 0.11f, 0.14f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.15f, 0.19f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.13f, 0.17f, 0.22f, 1.0f));
    }
    const bool clicked = ImGui::Button(label, ImVec2(0, 30));
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar();
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    if (active) {
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(min.x + 8.0f, max.y - 3.0f), ImVec2(max.x - 8.0f, max.y),
                                                  IM_COL32(78, 196, 214, 255), 2.0f);
    }
    if (dotKind != 0) {
        ImU32 color = IM_COL32(220, 70, 70, 255);
        if (dotKind == 1) color = IM_COL32(70, 200, 110, 255);
        else if (dotKind == 2) color = IM_COL32(230, 170, 60, 255);
        else if (dotKind == 4) {
            const float pulse = 0.45f + 0.55f * std::sin(static_cast<float>(ImGui::GetTime()) * 6.0f);
            color = IM_COL32(80, 210, 230, static_cast<int>(pulse * 255.0f));
        }
        ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(max.x - 7.0f, min.y + 7.0f), 3.5f, color);
    }
    if (clicked) setWorkspace(workspace);
    return clicked;
}

void MainWindow::drawRibbon() {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.06f, 0.07f, 0.09f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 8));
    ImGui::BeginChild("ribbon", ImVec2(0, 50), false, ImGuiWindowFlags_NoScrollbar);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Broadcast");
    ImGui::SameLine();
    ribbonButton("FM", Workspace::Fm, 0);
    ImGui::SameLine();
    ribbonButton("AM/MW/LW", Workspace::Am, 0);
    ImGui::SameLine();
    ribbonButton("SW", Workspace::Sw, 0);
    ImGui::SameLine();
    ribbonButton("VHF", Workspace::Vhf, 0);
    ImGui::SameLine();
    ribbonButton("UHF", Workspace::Uhf, 0);
    ImGui::SameLine();
    ribbonButton("HAM", Workspace::Ham, 0);
    ImGui::SameLine();
    ribbonButton("CB", Workspace::Cb, 0);
    ImGui::SameLine();
    ribbonButton("DAB/DAB+", Workspace::Dab, 0);
    ImGui::SameLine();
    ribbonButton("TV", Workspace::Tv, 0);

    ImGui::SameLine(0, 12);
    const ImVec2 divA = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(divA.x, divA.y + 4.0f), ImVec2(divA.x, divA.y + 28.0f),
                                        IM_COL32(70, 82, 96, 255), 1.0f);
    ImGui::Dummy(ImVec2(8, 30));
    ImGui::SameLine();
    ImGui::TextDisabled("Explore");
    ImGui::SameLine();
    const bool sweeping = explorer_.running() && !explorer_.paused();
    ribbonButton("RF Scanner", Workspace::RfScanner, sweeping ? 4 : 0);
    ImGui::SameLine();
    ribbonButton("Database", Workspace::Database, 0);
    ImGui::SameLine();
    ribbonButton("Recordings", Workspace::Recordings, 0);

    ImGui::SameLine(0, 12);
    const ImVec2 divB = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddLine(ImVec2(divB.x, divB.y + 4.0f), ImVec2(divB.x, divB.y + 28.0f),
                                        IM_COL32(70, 82, 96, 255), 1.0f);
    ImGui::Dummy(ImVec2(8, 30));
    ImGui::SameLine();
    ImGui::TextDisabled("System");
    ImGui::SameLine();
    int statusDot = 3;
    if (drivers_.switching() || sdrSwitchPending_ || dvbtSwitchPending_) statusDot = 2;
    else if (radio_.hardwareConnected() || drivers_.frontendPresent() || drivers_.donglePresent() ||
             explorer_.holdsHardware()) {
        statusDot = 1;
    }
    ribbonButton("Status", Workspace::Status, statusDot);

    // One shared Mute control visible in the same spot across every workspace
    const bool muted = sharedMuted();
    const char* muteLabel = muted ? "MUTED" : "Mute";
    const float muteBtnW = 86.0f;
    const float rightX = ImGui::GetWindowContentRegionMax().x - muteBtnW;
    if (rightX > ImGui::GetCursorPosX() + 10.0f) {
        ImGui::SameLine();
        ImGui::SetCursorPosX(rightX);
    } else {
        ImGui::SameLine(0, 12);
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, muted ? 1.5f : 1.0f);
    if (muted) {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.78f, 0.14f, 0.16f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.88f, 0.20f, 0.22f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.68f, 0.10f, 0.12f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 0.45f, 0.45f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.11f, 0.14f, 0.18f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.17f, 0.21f, 0.27f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.14f, 0.18f, 0.24f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.28f, 0.34f, 0.42f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.86f, 0.90f, 0.94f, 1.0f));
    }
    if (ImGui::Button(muteLabel, ImVec2(muteBtnW, 30))) {
        setSharedMute(!muted);
    }
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(2);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", muted ? "Audio is muted in all workspaces (click or press Space to unmute)"
                                      : "Mute audio across all workspaces (Space)");
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void MainWindow::drawWorkspace() {
    switch (workspace_) {
        case Workspace::Am: drawAmWorkspace(); break;
        case Workspace::Sw: drawSwWorkspace(); break;
        case Workspace::Vhf: drawVhfWorkspace(); break;
        case Workspace::Uhf: drawUhfWorkspace(); break;
        case Workspace::Ham: drawHamWorkspace(); break;
        case Workspace::Cb: drawCbWorkspace(); break;
        case Workspace::Dab: drawDabWorkspace(); break;
        case Workspace::Tv: drawTvWorkspace(); break;
        case Workspace::RfScanner: drawRfScannerWorkspace(); break;
        case Workspace::Database: drawDatabaseWorkspace(); break;
        case Workspace::Recordings: drawRecordingsWorkspace(); break;
        case Workspace::Status: drawStatusWorkspace(); break;
        case Workspace::Fm:
        default: drawFmWorkspace(); break;
    }
}

void MainWindow::setWorkspace(Workspace next) {
    if (next == workspace_) return;
    if (workspace_ == Workspace::Cb) {
        cbScanning_ = false;
        rememberCbDemod();
    }
    noteDiagnostic(std::string("Workspace ") + workspaceLabel(next));
    if (workspaceIsPassive(next)) {
        radio_.setHamReceive(false);
        workspace_ = next;
        sidebarTab_ = static_cast<int>(next);
        sidebarPicked_ = true;
        return;
    }
    if (explorer_.running() && !explorer_.paused() && next != Workspace::RfScanner) explorer_.pause();
    if (next != Workspace::Dab && dab_.active()) leaveDabTab();
    if (next != Workspace::Tv && tvSession_) leaveTvTab();
    radio_.setHamReceive(next == Workspace::Ham);
    workspace_ = next;
    sidebarTab_ = static_cast<int>(next);
    sidebarPicked_ = true;
    if (next == Workspace::Dab) {
        enterDabTab();
        if (!session_.dabService.empty() && dab_.status().serviceLabel.empty()) {
            dab_.requestService(dab_.status().block, 0, session_.dabService);
        }
        return;
    }
    if (next == Workspace::Tv) {
        enterTvTab();
        if (!session_.tvChannel.empty() && dvbt_.status().playingName.empty()) requestTvChannel(session_.tvChannel);
        return;
    }
#ifndef _WIN32
    if (watchingDvbt()) leaveDvbtMode();
    if (drivers_.dvbHoldsDongle()) requestSdrDriver();
    else if (!radio_.hardwareConnected() && radio_.sourceKind() != SourceKind::IqFile) radio_.autoConnect();
#else
    if (!radio_.hardwareConnected() && radio_.sourceKind() != SourceKind::IqFile) radio_.autoConnect();
#endif
    applyWorkspaceTuning(next);
}

void MainWindow::applyWorkspaceTuning(Workspace workspace) {
    auto cfg = radio_.demod();
    cfg.squelchEnabled = false;
    if (workspace == Workspace::Fm) {
        cfg.mode = DemodMode::WFM;
        cfg.bandwidthHz = defaultBandwidth(DemodMode::WFM);
        cfg.deemphasisUs = defaultDeemphasisUs(radio_.region());
        radio_.setDemod(cfg);
        if (radio_.directSampling() != DirectSampling::Disabled) radio_.setDirectSampling(DirectSampling::Disabled);
        if (radio_.vfoHz() < 87.5e6 || radio_.vfoHz() > 108.0e6) radio_.setVfo(98.0e6, true);
        const Region keep = radio_.region();
        if (const BandPlan* band = findBandPlan(keep == Region::UsNa ? "us-fm" : "eu-fm")) radio_.applyBand(*band);
        radio_.setRegion(keep);
        cfg = radio_.demod();
        cfg.squelchEnabled = false;
        radio_.setDemod(cfg);
    } else if (workspace == Workspace::Am) {
        if (amStepKhz_ != 9 && amStepKhz_ != 10) amStepKhz_ = radio_.region() == Region::UsNa ? 10 : 9;
        const double hz = radio_.vfoHz();
        const bool inLw = hz >= 148.0e3 && hz <= 283.0e3;
        const bool inMw = hz >= 530.0e3 && hz <= 1700.0e3;
        if (amBand_ == 1 || inLw) amBand_ = 1;
        else amBand_ = 0;
        const char* bandId = amBand_ == 1 ? "eu-lw" : (amStepKhz_ == 10 ? "us-mw" : "eu-mw");
        const Region keep = radio_.region();
        if (const BandPlan* band = findBandPlan(bandId)) radio_.applyBand(*band);
        radio_.setRegion(keep);
        radio_.setDirectSampling(DirectSampling::QBranch);
        if (amBand_ == 1 && !inLw) radio_.setVfo(198.0e3, true);
        if (amBand_ == 0 && !inMw) radio_.setVfo(amStepKhz_ == 10 ? 1010.0e3 : 909.0e3, true);
        cfg = radio_.demod();
        cfg.mode = DemodMode::AM;
        cfg.squelchEnabled = false;
        radio_.setDemod(cfg);
    } else if (workspace == Workspace::Sw) {
        const Region keep = radio_.region();
        if (const BandPlan* band = findBandPlan(keep == Region::UsNa ? "us-sw" : "eu-sw")) radio_.applyBand(*band);
        radio_.setRegion(keep);
        radio_.setDirectSampling(DirectSampling::QBranch);
        if (radio_.vfoHz() < 2.3e6 || radio_.vfoHz() > 26.1e6) radio_.setVfo(swHz_, true);
        else swHz_ = radio_.vfoHz();
        cfg = radio_.demod();
        if (cfg.mode != DemodMode::USB && cfg.mode != DemodMode::LSB && cfg.mode != DemodMode::CW) cfg.mode = DemodMode::AM;
        cfg.squelchEnabled = false;
        radio_.setDemod(cfg);
    } else if (workspace == Workspace::Vhf) {
        if (radio_.directSampling() != DirectSampling::Disabled) radio_.setDirectSampling(DirectSampling::Disabled);
        if (radio_.vfoHz() < 30.0e6 || radio_.vfoHz() > 300.0e6) radio_.setVfo(vhfHz_, true);
        else vhfHz_ = radio_.vfoHz();
        cfg = radio_.demod();
        if (cfg.mode != DemodMode::NFM && cfg.mode != DemodMode::AM && cfg.mode != DemodMode::WFM) {
            cfg.mode = DemodMode::NFM;
            cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        }
        cfg.squelchEnabled = true;
        radio_.setDemod(cfg);
    } else if (workspace == Workspace::Uhf) {
        if (radio_.directSampling() != DirectSampling::Disabled) radio_.setDirectSampling(DirectSampling::Disabled);
        if (radio_.vfoHz() < 300.0e6 || radio_.vfoHz() > 1700.0e6) radio_.setVfo(uhfHz_, true);
        else uhfHz_ = radio_.vfoHz();
        cfg = radio_.demod();
        if (cfg.mode != DemodMode::NFM && cfg.mode != DemodMode::AM && cfg.mode != DemodMode::WFM) {
            cfg.mode = DemodMode::NFM;
            cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        }
        cfg.squelchEnabled = true;
        radio_.setDemod(cfg);
    } else if (workspace == Workspace::RfScanner) {
        radio_.setDirectSampling(radio_.vfoHz() < 24.0e6 ? DirectSampling::QBranch : DirectSampling::Disabled);
    } else if (workspace == Workspace::Ham) {
        radio_.setHamReceive(true);
        const auto bands = hamBandsFor(radio_.region());
        const double hz = radio_.vfoHz();
        const HamBand* current = hamBandForFrequency(hz, radio_.region());
        if (!current) {
            const HamBand* fallback = nullptr;
            for (const auto& band : bands) {
                if (band.name == "20m") fallback = &band;
            }
            if (!fallback && !bands.empty()) fallback = &bands.front();
            if (fallback) {
                hamBand_ = 0;
                for (int i = 0; i < static_cast<int>(bands.size()); ++i) {
                    if (bands[static_cast<size_t>(i)].id == fallback->id) hamBand_ = i;
                }
                tuneHamFrequency(fallback->defaultHz, fallback->mode, fallback->bandwidthHz);
            }
        } else {
            radio_.setDirectSampling(hz < 24.0e6 ? DirectSampling::QBranch : DirectSampling::Disabled);
            hamHz_ = hz;
            for (int i = 0; i < static_cast<int>(bands.size()); ++i) {
                if (bands[static_cast<size_t>(i)].name == current->name) hamBand_ = i;
            }
            cfg = radio_.demod();
            if (cfg.mode != DemodMode::LSB && cfg.mode != DemodMode::USB && cfg.mode != DemodMode::CW &&
                cfg.mode != DemodMode::AM && cfg.mode != DemodMode::NFM) {
                cfg.mode = current->mode;
                cfg.bandwidthHz = current->bandwidthHz;
            }
            cfg.squelchEnabled = cfg.mode == DemodMode::NFM;
            radio_.setDemod(cfg);
        }
    } else if (workspace == Workspace::Cb) {
        radio_.setDirectSampling(DirectSampling::Disabled);
        const auto plans = cbPlansFor(radio_.region());
        if (cbPlan_ < 0 || cbPlan_ >= static_cast<int>(plans.size())) cbPlan_ = 0;
        const auto channels = cbChannels(plans[static_cast<size_t>(cbPlan_)]);
        const CbChannel* current = cbChannelForFrequency(channels, radio_.vfoHz());
        if (!current) current = findCbChannel(channels, cbChannel_);
        if (!current) current = findCbChannel(channels, 19);
        if (!cbModeAllowed(cbMode_)) {
            cbMode_ = defaultCbMode(radio_.region());
            cbBandwidthHz_ = defaultCbBandwidth(cbMode_, radio_.region());
        }
        if (cbBandwidthHz_ <= 0.0f) cbBandwidthHz_ = defaultCbBandwidth(cbMode_, radio_.region());
        if (current) tuneCbChannel(current->number, true);
        cfg = radio_.demod();
        cfg.mode = cbMode_;
        cfg.bandwidthHz = cbBandwidthHz_;
        cfg.squelchEnabled = true;
        radio_.setDemod(cfg);
        radio_.setDirectSampling(DirectSampling::Disabled);
    }
}

void MainWindow::listenToFrequency(double hz, DemodMode mode, float bandwidthHz) {
    const Workspace target = workspaceForListen(hz, bandwidthHz);
    if (target == Workspace::Dab) {
        setWorkspace(Workspace::Dab);
        if (const DabBlock* block = findDabBlockByFrequency(hz)) dab_.tuneBlock(block->name);
        return;
    }
    if (target == Workspace::Tv) {
        setWorkspace(Workspace::Tv);
        const DvbtService* best = nullptr;
        double bestErr = 1.5e6;
        for (const auto& svc : dvbt_.services()) {
            const double err = std::fabs(svc.frequencyHz - hz);
            if (err < bestErr) {
                bestErr = err;
                best = &svc;
            }
        }
        if (best) dvbt_.play(best->name);
        return;
    }
    setWorkspace(target);
    if (target == Workspace::Am) {
        amBand_ = (hz >= 148.0e3 && hz <= 283.0e3) ? 1 : 0;
        applyWorkspaceTuning(Workspace::Am);
    }
    auto cfg = radio_.demod();
    cfg.mode = mode;
    cfg.bandwidthHz = bandwidthHz > 0.0f ? bandwidthHz : defaultBandwidth(mode);
    cfg.squelchEnabled = target == Workspace::RfScanner;
    radio_.setDemod(cfg);
    radio_.setDirectSampling(hz < 24.0e6 ? DirectSampling::QBranch : DirectSampling::Disabled);
    radio_.setVfo(hz, true);
    if (target == Workspace::Sw) swHz_ = hz;
    if (target == Workspace::RfScanner) rfScannerMode_ = 0;
}

void MainWindow::drawSignalBar(float signalDb) {
    const float t = std::clamp((signalDb + 100.0f) / 80.0f, 0.0f, 1.0f);
    ImGui::ProgressBar(t, ImVec2(std::max(120.0f, ImGui::GetContentRegionAvail().x - 90.0f), 0), "");
    ImGui::SameLine();
    ImGui::Text("%.1f dBFS", signalDb);
}

void MainWindow::drawBroadcastControls(bool showSeek, bool showScan, const char* scanLabel) {
    auto cfg = radio_.demod();
    if (showSeek) {
        if (ImGui::Button("Seek -")) radio_.startSeek(-1);
        ImGui::SameLine();
        if (ImGui::Button("Seek +")) radio_.startSeek(1);
        ImGui::SameLine();
    }
    if (showScan) {
        if (radio_.bandScanning()) {
            if (ImGui::Button("Stop scan")) radio_.stopSeekScan();
        } else if (ImGui::Button(scanLabel)) {
            radio_.startBandScan();
        }
        ImGui::SameLine();
    }
    bool clean = radio_.clean().autoClean;
    if (ImGui::Checkbox("Auto Clean", &clean)) {
        auto cleanCfg = radio_.clean();
        cleanCfg.autoClean = clean;
        radio_.setClean(cleanCfg);
    }
    ImGui::SameLine();
    if (ImGui::Button("Save")) saveBookmark();
    ImGui::SameLine();
    const bool recording = radio_.audioRecorder().recording();
    if (ImGui::Button(recording ? "Stop WAV" : "Record WAV")) {
        if (recording) radio_.audioRecorder().stop();
        else radio_.startAudioRecording();
    }
    float volume = cfg.volume;
    ImGui::SetNextItemWidth(180);
    if (ImGui::SliderFloat("Volume", &volume, 0.0f, 1.0f, "%.2f")) {
        cfg.volume = volume;
        radio_.setDemod(cfg);
    }
}

void MainWindow::drawStationList(const char* id, const char* bandFilter) {
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##station_search", "Search stations", stationQuery_, sizeof(stationQuery_));
    std::vector<StationRow> rows;
    std::unordered_map<long long, size_t> index;
    const std::string band = bandFilter ? bandFilter : "";

    auto acceptHz = [&](double hz) {
        if (band == "FM") return hz >= 87.5e6 && hz <= 108.0e6;
        if (band == "AM") {
            if (amBand_ == 1) return hz >= 148.0e3 && hz <= 283.0e3;
            return hz >= 530.0e3 && hz <= 1700.0e3;
        }
        if (band == "SW") return hz >= 2.3e6 && hz <= 26.1e6;
        return true;
    };
    const double mergeHz = band == "FM" ? 40000.0 : 1500.0;
    auto upsert = [&](StationRow row) {
        if (!acceptHz(row.hz)) return;
        if (!matchesQuery(row.name + " " + row.detail, stationQuery_)) return;
        const long long key = static_cast<long long>(std::llround(row.hz / mergeHz));
        for (long long delta = -1; delta <= 1; ++delta) {
            const auto found = index.find(key + delta);
            if (found == index.end()) continue;
            StationRow& existing = rows[found->second];
            if (std::fabs(existing.hz - row.hz) > mergeHz) continue;
            if (row.favourite) existing.favourite = true;
            if (existing.name.empty() || existing.name == "Scanned signal" ||
                (row.favourite && !existing.favourite)) {
                existing.name = row.name;
                existing.detail = row.detail;
            }
            return;
        }
        index[key] = rows.size();
        rows.push_back(std::move(row));
    };

    if (band == "SW") {
        struct MeterBand { const char* name; double hz; };
        const MeterBand bands[] = {{"120m", 2.400e6}, {"90m", 3.300e6}, {"75m", 3.950e6}, {"60m", 4.900e6},
                                   {"49m", 6.050e6},  {"41m", 7.300e6}, {"31m", 9.600e6}, {"25m", 11.800e6},
                                   {"22m", 13.700e6}, {"19m", 15.400e6}, {"16m", 17.700e6}, {"15m", 18.950e6},
                                   {"13m", 21.650e6}, {"11m", 25.800e6}};
        for (const auto& meter : bands) {
            StationRow row;
            row.name = std::string(meter.name) + " band";
            row.hz = meter.hz;
            row.mode = DemodMode::AM;
            row.bandwidthHz = 10000.0f;
            char detail[48];
            std::snprintf(detail, sizeof(detail), "Meter band  %.3f MHz", meter.hz / 1e6);
            row.detail = detail;
            upsert(std::move(row));
        }
        for (const auto& entry : radio_.freqDb().browserRows(radio_.region(), false)) {
            if (entry.range) continue;
            if (entry.frequencyHz < 2.3e6 || entry.frequencyHz > 26.1e6) continue;
            StationRow row;
            row.name = entry.label;
            row.hz = entry.frequencyHz;
            row.mode = entry.recommendedMode.empty() ? DemodMode::AM : demodModeFromName(entry.recommendedMode);
            row.bandwidthHz = entry.recommendedBandwidthHz > 0.0f ? entry.recommendedBandwidthHz : 10000.0f;
            char detail[64];
            std::snprintf(detail, sizeof(detail), "%s  %.3f MHz", entry.category.c_str(), row.hz / 1e6);
            row.detail = detail;
            upsert(std::move(row));
        }
    }

    for (const auto& station : civilian_.stations()) {
        const bool fm = station.band == "FM";
        const bool am = station.band == "AM/MW" || station.band == "AM" || station.band == "MW";
        const bool lw = station.band == "LW";
        if (band == "FM" && !fm) continue;
        if (band == "AM" && !am && !lw) continue;
        if (band == "SW") continue;
        if (!regionAllowsCountry(radio_.region(), station.country)) continue;
        StationRow row;
        row.name = station.station;
        row.hz = static_cast<double>(station.freqKhz) * 1000.0;
        row.mode = fm ? DemodMode::WFM : DemodMode::AM;
        row.bandwidthHz = defaultBandwidth(row.mode);
        char detail[96];
        std::snprintf(detail, sizeof(detail), "%s  %.3f %s", station.country.c_str(), fm ? row.hz / 1e6 : row.hz / 1e3,
                      fm ? "MHz" : "kHz");
        row.detail = detail;
        upsert(std::move(row));
    }
    for (const auto& bookmark : radio_.bookmarks().all()) {
        if (!bookmark.favourite) continue;
        StationRow row;
        row.name = bookmark.name;
        row.hz = bookmark.frequencyHz;
        row.mode = bookmark.mode;
        row.bandwidthHz = bookmark.bandwidthHz;
        row.favourite = true;
        char detail[64];
        std::snprintf(detail, sizeof(detail), "Favourite  %.4f MHz", row.hz / 1e6);
        row.detail = detail;
        upsert(std::move(row));
    }
    for (const auto& signal : radio_.scanHistory().master()) {
        StationRow row;
        row.name = !signal.dbLabel.empty() ? signal.dbLabel
                   : !signal.channelName.empty() ? signal.channelName
                                                 : "Scanned signal";
        row.hz = signal.frequencyHz;
        row.mode = signal.mode;
        row.bandwidthHz = signal.bandwidthHz;
        char detail[64];
        if (row.hz < 2.0e6) std::snprintf(detail, sizeof(detail), "Scanned  %.0f kHz", row.hz / 1e3);
        else std::snprintf(detail, sizeof(detail), "Scanned  %.3f MHz", row.hz / 1e6);
        row.detail = detail;
        upsert(std::move(row));
    }
    for (auto& row : rows) {
        for (const auto& bookmark : radio_.bookmarks().all()) {
            if (bookmark.favourite && std::fabs(bookmark.frequencyHz - row.hz) < 1500.0) row.favourite = true;
        }
    }
    std::sort(rows.begin(), rows.end(), [](const StationRow& a, const StationRow& b) {
        if (a.favourite != b.favourite) return a.favourite;
        return a.hz < b.hz;
    });

    ImGui::BeginChild(id, ImVec2(0, 0), true);
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(rows.size()), 40.0f);
    while (clipper.Step()) {
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const auto& row = rows[static_cast<size_t>(i)];
            ImGui::PushID(i);
            const bool tuned = std::fabs(radio_.vfoHz() - row.hz) < 1500.0;
            char label[192];
            std::snprintf(label, sizeof(label), "%s\n%s", row.name.c_str(), row.detail.c_str());
            if (ImGui::Selectable(label, tuned, 0, ImVec2(std::max(40.0f, ImGui::GetContentRegionAvail().x - 36.0f), 36.0f))) {
                listenToFrequency(row.hz, row.mode, row.bandwidthHz);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(row.favourite ? "*" : "+")) {
                toggleStationFavourite(row.name, row.hz, row.mode, row.bandwidthHz, band);
            }
            ImGui::PopID();
        }
    }
    if (rows.empty()) ImGui::TextDisabled("No stations match this list yet.");
    ImGui::EndChild();
}

void MainWindow::drawFmWorkspace() {
    drawDriverNotice();
    const float listW = 380.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("fm_stage", ImVec2(std::max(320.0f, avail.x - listW - 8.0f), avail.y), true);
    ImGui::TextDisabled("Broadcast FM");
    std::string ps = radio_.rdsPs();
    while (!ps.empty() && ps.back() == ' ') ps.pop_back();
    const std::string label = !ps.empty() ? ps : radio_.stationLabel();
    if (fontVfo_) ImGui::PushFont(fontVfo_);
    ImGui::Text("%.1f", radio_.vfoHz() / 1e6);
    if (fontVfo_) ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextUnformatted("MHz");
    if (fontUiBold_) ImGui::PushFont(fontUiBold_);
    ImGui::TextWrapped("%s", label.empty() ? "No RDS name yet" : label.c_str());
    if (fontUiBold_) ImGui::PopFont();
    ImGui::TextDisabled("RDS PS  %s", ps.empty() ? "-" : ps.c_str());
    ImGui::BeginChild("fm_rds", ImVec2(0, 110), true);
    ImGui::TextUnformatted("RDS Radio Text");
    ImGui::TextWrapped("%s", radio_.rdsRadioText().empty() ? "Waiting for Radio Text" : radio_.rdsRadioText().c_str());
    ImGui::EndChild();
    drawBroadcastControls(true, true, "Scan FM Band");
    ImGui::TextUnformatted("Signal");
    drawSignalBar(radio_.signalDb());
    if (!radio_.hardwareConnected() && radio_.sourceKind() != SourceKind::IqFile) {
        ImGui::TextColored(ImVec4(1, 0.82f, 0.35f, 1), "Connect NESDR SMArt v5 to listen.");
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("fm_list_wrap", ImVec2(listW, avail.y), true);
    ImGui::TextUnformatted("FM Station List");
    drawStationList("fm_stations", "FM");
    ImGui::EndChild();
}

void MainWindow::drawAmWorkspace() {
    drawDriverNotice();
    const float listW = 380.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("am_stage", ImVec2(std::max(320.0f, avail.x - listW - 8.0f), avail.y), true);
    ImGui::TextDisabled("Medium wave and long wave");
    if (ImGui::RadioButton("MW", amBand_ == 0)) {
        amBand_ = 0;
        applyWorkspaceTuning(Workspace::Am);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("LW", amBand_ == 1)) {
        amBand_ = 1;
        applyWorkspaceTuning(Workspace::Am);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("9 kHz", amStepKhz_ == 9)) {
        amStepKhz_ = 9;
        applyWorkspaceTuning(Workspace::Am);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("10 kHz", amStepKhz_ == 10)) {
        amStepKhz_ = 10;
        applyWorkspaceTuning(Workspace::Am);
    }
    if (ImGui::Button("- step")) radio_.setVfo(radio_.vfoHz() - amStepKhz_ * 1000.0, true);
    ImGui::SameLine();
    if (ImGui::Button("+ step")) radio_.setVfo(radio_.vfoHz() + amStepKhz_ * 1000.0, true);
    if (fontVfo_) ImGui::PushFont(fontVfo_);
    ImGui::Text("%.0f", radio_.vfoHz() / 1e3);
    if (fontVfo_) ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextUnformatted("kHz");
    ImGui::TextWrapped("%s", radio_.stationLabel().empty() ? (amBand_ == 1 ? "Long wave" : "Medium wave")
                                                           : radio_.stationLabel().c_str());
    auto clean = radio_.clean();
    if (ImGui::Checkbox("Noise Blanker", &clean.noiseBlanker)) radio_.setClean(clean);
    drawBroadcastControls(true, true, amBand_ == 1 ? "Scan LW" : "Scan MW");
    ImGui::TextUnformatted("Signal");
    drawSignalBar(radio_.signalDb());
    ImGui::TextDisabled("Q-branch direct sampling is on for MW 530-1700 kHz and LW 148-283 kHz.");
    if (!radio_.hardwareConnected() && radio_.sourceKind() != SourceKind::IqFile) {
        ImGui::TextColored(ImVec4(1, 0.82f, 0.35f, 1), "Connect NESDR SMArt v5 to listen.");
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("am_list_wrap", ImVec2(listW, avail.y), true);
    ImGui::TextUnformatted("MW / LW Station List");
    drawStationList("am_stations", "AM");
    ImGui::EndChild();
}

void MainWindow::drawSwWorkspace() {
    drawDriverNotice();
    const float listW = 360.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("sw_stage", ImVec2(std::max(320.0f, avail.x - listW - 8.0f), avail.y), true);
    ImGui::TextDisabled("Shortwave");
    struct MeterBand { const char* name; double hz; };
    const MeterBand bands[] = {{"120m", 2.400e6}, {"90m", 3.300e6}, {"75m", 3.950e6}, {"60m", 4.900e6},
                               {"49m", 6.050e6},  {"41m", 7.300e6}, {"31m", 9.600e6}, {"25m", 11.800e6},
                               {"22m", 13.700e6}, {"19m", 15.400e6}, {"16m", 17.700e6}, {"15m", 18.950e6},
                               {"13m", 21.650e6}, {"11m", 25.800e6}};
    for (int i = 0; i < 14; ++i) {
        if (i && i != 7) ImGui::SameLine();
        ImGui::PushID(i);
        if (ImGui::SmallButton(bands[i].name)) {
            swHz_ = bands[i].hz;
            listenToFrequency(swHz_, DemodMode::AM, 10000.0f);
        }
        ImGui::PopID();
    }
    auto cfg = radio_.demod();
    const char* modes[] = {"AM", "USB", "LSB", "CW"};
    int mode = cfg.mode == DemodMode::USB ? 1 : cfg.mode == DemodMode::LSB ? 2 : cfg.mode == DemodMode::CW ? 3 : 0;
    ImGui::SetNextItemWidth(120);
    if (ImGui::Combo("Mode", &mode, modes, 4)) {
        cfg.mode = mode == 1 ? DemodMode::USB : mode == 2 ? DemodMode::LSB : mode == 3 ? DemodMode::CW : DemodMode::AM;
        cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("100 Hz", swStepHz_ == 100)) swStepHz_ = 100;
    ImGui::SameLine();
    if (ImGui::RadioButton("1 kHz", swStepHz_ == 1000)) swStepHz_ = 1000;
    ImGui::SameLine();
    if (ImGui::RadioButton("5 kHz", swStepHz_ == 5000)) swStepHz_ = 5000;
    if (ImGui::Button("Fine -")) radio_.setVfo(radio_.vfoHz() - swStepHz_, true);
    ImGui::SameLine();
    if (ImGui::Button("Fine +")) radio_.setVfo(radio_.vfoHz() + swStepHz_, true);
    if (fontVfo_) ImGui::PushFont(fontVfo_);
    ImGui::Text("%.3f", radio_.vfoHz() / 1e6);
    if (fontVfo_) ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextUnformatted("MHz");
    bool squelch = cfg.squelchEnabled;
    if (ImGui::Checkbox("Squelch", &squelch)) {
        cfg.squelchEnabled = squelch;
        radio_.setDemod(cfg);
    }
    drawBroadcastControls(false, false, "");
    ImGui::TextUnformatted("Signal");
    drawSignalBar(radio_.signalDb());
    ImGui::Checkbox("Compact waterfall", &swWaterfall_);
    if (swWaterfall_) {
        auto hit = spectrumView_.draw(radio_.spectrum(), radio_.vfoHz(), radio_.demod().bandwidthHz, radio_.demod().mode,
                                      view_, 210.0f);
        if (hit.tuned) radio_.setVfo(hit.tunedHz, true);
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("sw_list_wrap", ImVec2(listW, avail.y), true);
    ImGui::TextUnformatted("Shortwave Station & Band List");
    drawStationList("sw_stations", "SW");
    ImGui::EndChild();
}

void MainWindow::drawVhfWorkspace() {
    drawDriverNotice();
    struct SubBand {
        const char* label;
        double startHz;
        double endHz;
        double defaultHz;
        DemodMode mode;
        float bwHz;
    };
    static const SubBand kBands[] = {
        {"Airband (118-137 AM)", 118.0e6, 137.0e6, 121.500e6, DemodMode::AM, 10000.0f},
        {"2m Amateur (144-146 NFM)", 144.0e6, 146.0e6, 145.500e6, DemodMode::NFM, 12500.0f},
        {"Marine VHF (156-163 NFM)", 156.0e6, 163.0e6, 156.800e6, DemodMode::NFM, 12500.0f},
        {"VHF Low PMR (66-88 NFM)", 66.0e6, 88.0e6, 71.500e6, DemodMode::NFM, 12500.0f},
        {"VHF High PMR (164-174 NFM)", 164.0e6, 174.0e6, 165.050e6, DemodMode::NFM, 12500.0f},
        {"Weather / NOAA (162.4-162.55 NFM)", 162.400e6, 162.550e6, 162.550e6, DemodMode::NFM, 12500.0f},
    };
    struct QuickCh {
        const char* name;
        double hz;
        DemodMode mode;
        float bwHz;
    };
    static const QuickCh kChannels[] = {
        {"Airband Emergency / Guard", 121.500e6, DemodMode::AM, 10000.0f},
        {"Airband Heathrow ATIS", 128.075e6, DemodMode::AM, 10000.0f},
        {"Airband Approach", 119.725e6, DemodMode::AM, 10000.0f},
        {"2m Amateur FM Calling", 145.500e6, DemodMode::NFM, 12500.0f},
        {"2m APRS Packet", 144.800e6, DemodMode::NFM, 12500.0f},
        {"ISS Voice Downlink", 145.800e6, DemodMode::NFM, 12500.0f},
        {"Marine Ch 16 Distress/Calling", 156.800e6, DemodMode::NFM, 12500.0f},
        {"Marine Ch 06 Inter-ship", 156.300e6, DemodMode::NFM, 12500.0f},
        {"Marine Ch 72 Leisure", 156.625e6, DemodMode::NFM, 12500.0f},
        {"NOAA Weather WX1", 162.550e6, DemodMode::NFM, 12500.0f},
        {"NOAA Weather WX2", 162.400e6, DemodMode::NFM, 12500.0f},
        {"NOAA Weather WX3", 162.475e6, DemodMode::NFM, 12500.0f},
    };

    const float listW = 340.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("vhf_tuner", ImVec2(std::max(320.0f, avail.x - listW - 8.0f), avail.y), true);
    ImGui::TextDisabled("VHF (30 - 300 MHz)");
    for (int i = 0; i < 6; ++i) {
        if (i % 3 != 0) ImGui::SameLine();
        ImGui::PushID(i);
        const bool on = vhfPreset_ == i;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.34f, 0.44f, 1));
        if (ImGui::Button(kBands[i].label)) {
            vhfPreset_ = i;
            vhfHz_ = kBands[i].defaultHz;
            auto cfg = radio_.demod();
            cfg.mode = kBands[i].mode;
            cfg.bandwidthHz = kBands[i].bwHz;
            radio_.setDemod(cfg);
            radio_.setDirectSampling(DirectSampling::Disabled);
            radio_.setVfo(vhfHz_, true);
        }
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
    }

    auto cfg = radio_.demod();
    const char* modes[] = {"NFM", "AM", "WFM"};
    int modeIdx = cfg.mode == DemodMode::AM ? 1 : cfg.mode == DemodMode::WFM ? 2 : 0;
    ImGui::SetNextItemWidth(90);
    if (ImGui::Combo("Mode", &modeIdx, modes, 3)) {
        cfg.mode = modeIdx == 1 ? DemodMode::AM : modeIdx == 2 ? DemodMode::WFM : DemodMode::NFM;
        cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    bool squelch = cfg.squelchEnabled;
    if (ImGui::Checkbox("Squelch", &squelch)) {
        cfg.squelchEnabled = squelch;
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    if (ImGui::SliderFloat("##vhf_sql", &cfg.squelchDb, -90.0f, -20.0f, "%.0f dB")) radio_.setDemod(cfg);

    if (fontVfo_) ImGui::PushFont(fontVfo_);
    ImGui::Text("%.4f", radio_.vfoHz() / 1e6);
    if (fontVfo_) ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextUnformatted("MHz");
    if (radio_.vfoHz() >= 30.0e6 && radio_.vfoHz() <= 300.0e6) vhfHz_ = radio_.vfoHz();

    drawBroadcastControls(true, true, "Scan VHF Band");
    ImGui::TextUnformatted("Signal");
    drawSignalBar(radio_.signalDb());
    const float specH = std::max(180.0f, ImGui::GetContentRegionAvail().y - 6.0f);
    auto hit = spectrumView_.draw(radio_.spectrum(), radio_.vfoHz(), radio_.demod().bandwidthHz, radio_.demod().mode,
                                  view_, specH);
    if (hit.tuned) {
        vhfHz_ = hit.tunedHz;
        radio_.setVfo(hit.tunedHz, true);
    }
    if (hit.panned) radio_.setVfo(hit.tunedHz, true);
    if (hit.wheelSteps != 0.0f) radio_.setVfo(radio_.vfoHz() + (hit.wheelSteps > 0 ? 12500.0 : -12500.0), true);
    if (hit.bandwidthChanged) {
        cfg.bandwidthHz = hit.bandwidthHz;
        radio_.setDemod(cfg);
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("vhf_list_wrap", ImVec2(listW, avail.y), true);
    ImGui::TextUnformatted("VHF Channels & Stations");
    ImGui::BeginChild("vhf_quick_chs", ImVec2(0, 0), false);
    for (int i = 0; i < static_cast<int>(sizeof(kChannels) / sizeof(kChannels[0])); ++i) {
        ImGui::PushID(i);
        char row[128];
        std::snprintf(row, sizeof(row), "%.4f MHz  %s (%s)", kChannels[i].hz / 1e6, kChannels[i].name,
                      demodModeName(kChannels[i].mode));
        if (ImGui::Selectable(row, std::fabs(radio_.vfoHz() - kChannels[i].hz) < 1000.0)) {
            vhfHz_ = kChannels[i].hz;
            auto c = radio_.demod();
            c.mode = kChannels[i].mode;
            c.bandwidthHz = kChannels[i].bwHz;
            radio_.setDemod(c);
            radio_.setDirectSampling(DirectSampling::Disabled);
            radio_.setVfo(kChannels[i].hz, true);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

void MainWindow::drawUhfWorkspace() {
    drawDriverNotice();
    struct SubBand {
        const char* label;
        double startHz;
        double endHz;
        double defaultHz;
        DemodMode mode;
        float bwHz;
    };
    static const SubBand kBands[] = {
        {"UHF Airband (225-400 AM)", 225.0e6, 400.0e6, 243.000e6, DemodMode::AM, 10000.0f},
        {"70cm Amateur (430-440 NFM)", 430.0e6, 440.0e6, 433.500e6, DemodMode::NFM, 12500.0f},
        {"ISM 433.92 MHz", 433.05e6, 434.79e6, 433.920e6, DemodMode::NFM, 12500.0f},
        {"PMR446 (446.0-446.2 NFM)", 446.0e6, 446.2e6, 446.00625e6, DemodMode::NFM, 12500.0f},
        {"UHF Business (450-470 NFM)", 450.0e6, 470.0e6, 453.000e6, DemodMode::NFM, 12500.0f},
        {"FRS / GMRS (462-467 NFM)", 462.5e6, 467.7e6, 462.5625e6, DemodMode::NFM, 12500.0f},
        {"ISM 868 MHz (NFM)", 868.0e6, 868.6e6, 868.300e6, DemodMode::NFM, 12500.0f},
    };
    struct QuickCh {
        const char* name;
        double hz;
        DemodMode mode;
        float bwHz;
    };
    static const QuickCh kChannels[] = {
        {"UHF Airband Military Guard", 243.000e6, DemodMode::AM, 10000.0f},
        {"70cm Amateur FM Calling", 433.500e6, DemodMode::NFM, 12500.0f},
        {"ISM / Telemetry 433.920", 433.920e6, DemodMode::NFM, 12500.0f},
        {"PMR446 Ch 1", 446.00625e6, DemodMode::NFM, 12500.0f},
        {"PMR446 Ch 2", 446.01875e6, DemodMode::NFM, 12500.0f},
        {"PMR446 Ch 3", 446.03125e6, DemodMode::NFM, 12500.0f},
        {"PMR446 Ch 4", 446.04375e6, DemodMode::NFM, 12500.0f},
        {"PMR446 Ch 5", 446.05625e6, DemodMode::NFM, 12500.0f},
        {"PMR446 Ch 6", 446.06875e6, DemodMode::NFM, 12500.0f},
        {"PMR446 Ch 7", 446.08125e6, DemodMode::NFM, 12500.0f},
        {"PMR446 Ch 8", 446.09375e6, DemodMode::NFM, 12500.0f},
        {"FRS / GMRS Ch 1", 462.5625e6, DemodMode::NFM, 12500.0f},
        {"ISM 868.300 MHz", 868.300e6, DemodMode::NFM, 12500.0f},
    };

    const float listW = 340.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("uhf_tuner", ImVec2(std::max(320.0f, avail.x - listW - 8.0f), avail.y), true);
    ImGui::TextDisabled("UHF (300 - 1700 MHz)");
    for (int i = 0; i < 7; ++i) {
        if (i != 0 && i != 3 && i != 6) ImGui::SameLine();
        ImGui::PushID(i);
        const bool on = uhfPreset_ == i;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.34f, 0.44f, 1));
        if (ImGui::Button(kBands[i].label)) {
            uhfPreset_ = i;
            uhfHz_ = kBands[i].defaultHz;
            auto cfg = radio_.demod();
            cfg.mode = kBands[i].mode;
            cfg.bandwidthHz = kBands[i].bwHz;
            radio_.setDemod(cfg);
            radio_.setDirectSampling(DirectSampling::Disabled);
            radio_.setVfo(uhfHz_, true);
        }
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
    }

    auto cfg = radio_.demod();
    const char* modes[] = {"NFM", "AM", "WFM"};
    int modeIdx = cfg.mode == DemodMode::AM ? 1 : cfg.mode == DemodMode::WFM ? 2 : 0;
    ImGui::SetNextItemWidth(90);
    if (ImGui::Combo("Mode", &modeIdx, modes, 3)) {
        cfg.mode = modeIdx == 1 ? DemodMode::AM : modeIdx == 2 ? DemodMode::WFM : DemodMode::NFM;
        cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    bool squelch = cfg.squelchEnabled;
    if (ImGui::Checkbox("Squelch", &squelch)) {
        cfg.squelchEnabled = squelch;
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    if (ImGui::SliderFloat("##uhf_sql", &cfg.squelchDb, -90.0f, -20.0f, "%.0f dB")) radio_.setDemod(cfg);

    if (fontVfo_) ImGui::PushFont(fontVfo_);
    ImGui::Text("%.4f", radio_.vfoHz() / 1e6);
    if (fontVfo_) ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextUnformatted("MHz");
    if (radio_.vfoHz() >= 225.0e6 && radio_.vfoHz() <= 1700.0e6) uhfHz_ = radio_.vfoHz();

    drawBroadcastControls(true, true, "Scan UHF Band");
    ImGui::TextUnformatted("Signal");
    drawSignalBar(radio_.signalDb());
    const float specH = std::max(180.0f, ImGui::GetContentRegionAvail().y - 6.0f);
    auto hit = spectrumView_.draw(radio_.spectrum(), radio_.vfoHz(), radio_.demod().bandwidthHz, radio_.demod().mode,
                                  view_, specH);
    if (hit.tuned) {
        uhfHz_ = hit.tunedHz;
        radio_.setVfo(hit.tunedHz, true);
    }
    if (hit.panned) radio_.setVfo(hit.tunedHz, true);
    if (hit.wheelSteps != 0.0f) radio_.setVfo(radio_.vfoHz() + (hit.wheelSteps > 0 ? 12500.0 : -12500.0), true);
    if (hit.bandwidthChanged) {
        cfg.bandwidthHz = hit.bandwidthHz;
        radio_.setDemod(cfg);
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("uhf_list_wrap", ImVec2(listW, avail.y), true);
    ImGui::TextUnformatted("UHF Channels & Stations");
    ImGui::BeginChild("uhf_quick_chs", ImVec2(0, 0), false);
    for (int i = 0; i < static_cast<int>(sizeof(kChannels) / sizeof(kChannels[0])); ++i) {
        ImGui::PushID(i);
        char row[128];
        std::snprintf(row, sizeof(row), "%.5f MHz  %s (%s)", kChannels[i].hz / 1e6, kChannels[i].name,
                      demodModeName(kChannels[i].mode));
        if (ImGui::Selectable(row, std::fabs(radio_.vfoHz() - kChannels[i].hz) < 1000.0)) {
            uhfHz_ = kChannels[i].hz;
            auto c = radio_.demod();
            c.mode = kChannels[i].mode;
            c.bandwidthHz = kChannels[i].bwHz;
            radio_.setDemod(c);
            radio_.setDirectSampling(DirectSampling::Disabled);
            radio_.setVfo(kChannels[i].hz, true);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

void MainWindow::drawDabWorkspace() {
    drawDriverNotice();
    if (dab_.scanHits().empty()) dab_.loadSavedScan();
    const DabStatus st = dab_.status();
    const float listW = 400.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("dab_list", ImVec2(listW, avail.y), true);
    ImGui::TextUnformatted("DAB Station List");
    if (st.scanning) {
        if (ImGui::Button("Stop scan")) dab_.stopScan();
        ImGui::ProgressBar(st.scanProgress, ImVec2(-1, 0));
    } else if (ImGui::Button("Scan DAB")) {
        dab_.startScan();
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##dab_search", "Search stations", dabQuery_, sizeof(dabQuery_));
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##dab_ensemble", "Ensemble filter", dabEnsemble_, sizeof(dabEnsemble_));
    const auto hits = dab_.scanHits();
    ImGui::BeginChild("dab_hits", ImVec2(0, 0), true);
    for (int hitIndex = 0; hitIndex < static_cast<int>(hits.size()); ++hitIndex) {
        const auto& hit = hits[static_cast<size_t>(hitIndex)];
        if (!matchesQuery(hit.ensemble + " " + hit.block, dabEnsemble_)) continue;
        ImGui::PushID(hitIndex);
        ImGui::PushID(hit.block.c_str());
        ImGui::PushID(hit.ensemble.c_str());
        ImGui::Separator();
        ImGui::Text("%s  %s", hit.block.c_str(), hit.ensemble.c_str());
        for (int svcIndex = 0; svcIndex < static_cast<int>(hit.services.size()); ++svcIndex) {
            const auto& svc = hit.services[static_cast<size_t>(svcIndex)];
            if (!matchesQuery(svc.label, dabQuery_)) continue;
            ImGui::PushID(svcIndex);
            ImGui::PushID(static_cast<int>(svc.serviceId));
            ImGui::PushID(svc.label.c_str());
            bool favourite = false;
            for (const auto& bookmark : radio_.bookmarks().all()) {
                if (bookmark.favourite && bookmark.name == svc.label && bookmark.group == "DAB") favourite = true;
            }
            if (ImGui::Selectable(svc.label.c_str(), svc.label == st.serviceLabel)) {
                dab_.requestService(hit.block, svc.serviceId, svc.label);
                session_.dabService = svc.label;
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(favourite ? "*" : "+")) {
                toggleStationFavourite(svc.label, hit.frequencyHz, DemodMode::WFM, 150000.0f, "DAB");
            }
            ImGui::PopID();
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
    }
    if (hits.empty()) ImGui::TextDisabled("Scan DAB to fill this list from the dongle.");
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("dab_now", ImVec2(0, avail.y), true);
    ImGui::TextDisabled("Now Playing");
    if (dab_.servicePending()) {
        ImGui::TextWrapped("Tuning %s — waiting for %s...", dab_.pendingBlock().c_str(), dab_.pendingLabel().c_str());
    } else {
        if (fontVfo_) ImGui::PushFont(fontVfo_);
        ImGui::TextWrapped("%s", st.serviceLabel.empty() ? "Select a station" : st.serviceLabel.c_str());
        if (fontVfo_) ImGui::PopFont();
    }
    if (!st.message.empty()) ImGui::TextWrapped("%s", st.message.c_str());
    ImGui::Text("%s   %s   %.3f MHz", st.ensemble.empty() ? "No ensemble" : st.ensemble.c_str(),
                st.block.empty() ? "-" : st.block.c_str(), st.frequencyHz / 1e6);
    if (!st.codec.empty()) {
        ImGui::SameLine();
        ImGui::TextDisabled("%s  %d kbps", st.codec.c_str(), st.bitrateKbps);
    } else if (st.bitrateKbps > 0) {
        ImGui::Text("%d kbps", st.bitrateKbps);
    }
    ImGui::BeginChild("dab_dls", ImVec2(0, 96), true);
    ImGui::TextUnformatted("DLS");
    ImGui::TextWrapped("%s", st.dls.empty() ? "No DLS text yet" : st.dls.c_str());
    ImGui::EndChild();
    ImGui::TextUnformatted("Signal");
    drawSignalBar(st.signalDb);
    auto cfg = radio_.demod();
    float volume = cfg.volume;
    ImGui::SetNextItemWidth(180);
    if (ImGui::SliderFloat("Volume", &volume, 0, 1, "%.2f")) {
        cfg.volume = volume;
        radio_.setDemod(cfg);
    }
    const bool recording = radio_.audioRecorder().recording();
    if (ImGui::Button(recording ? "Stop WAV" : "Record WAV")) {
        if (recording) radio_.audioRecorder().stop();
        else radio_.startAudioRecording();
    }
    if (!radio_.hardwareConnected()) ImGui::TextColored(ImVec4(1, 0.82f, 0.35f, 1), "Connect NESDR SMArt v5 for DAB.");
    ImGui::EndChild();
}

void MainWindow::drawTvWorkspace() {
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float listW = tvTheater_ ? 0.0f : 340.0f;
    if (!tvTheater_) {
        ImGui::BeginChild("tv_list", ImVec2(listW, avail.y), true);
        ImGui::TextUnformatted("TV Channel List");
        if (ImGui::RadioButton("Freeview SD", tvMode_ == 0)) {
            tvMode_ = 0;
            enterDvbtMode();
        }
        ImGui::SameLine();
        if (ImGui::RadioButton("Analogue TV", tvMode_ == 1)) {
            tvMode_ = 1;
            enterAnalogMode();
        }
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##tv_search", "Search channels", tvQuery_, sizeof(tvQuery_));
        if (tvMode_ == 0) {
            const auto scanStatus = dvbt_.status();
            if (scanStatus.scanning) {
                if (ImGui::Button("Stop scan")) dvbt_.stopScan();
            } else if (ImGui::Button("Scan Freeview SD")) {
#ifdef _WIN32
                radio_.setHotplugPaused(true);
                radio_.releaseHardware();
#endif
                dvbt_.startScan(false);
            }
            if (scanStatus.scanning) ImGui::ProgressBar(scanStatus.scanProgress, ImVec2(-1, 0));
            if (drivers_.switching()) ImGui::TextUnformatted("Switching to DVB-T…");
            if (!drivers_.status().empty()) ImGui::TextWrapped("Driver  %s", drivers_.status().c_str());
            if (!scanStatus.message.empty()) ImGui::TextWrapped("%s", scanStatus.message.c_str());
            if (!scanStatus.scanLine.empty()) ImGui::TextWrapped("%s", scanStatus.scanLine.c_str());
            auto services = dvbt_.services();
            std::sort(services.begin(), services.end(), [](const DvbtService& a, const DvbtService& b) {
                if (a.lcn != b.lcn) return a.lcn < b.lcn;
                return a.name < b.name;
            });
            ImGui::BeginChild("tv_channels", ImVec2(0, 0), true);
            for (int svcIndex = 0; svcIndex < static_cast<int>(services.size()); ++svcIndex) {
                const auto& svc = services[static_cast<size_t>(svcIndex)];
                if (!matchesQuery(svc.name, tvQuery_)) continue;
                ImGui::PushID(svcIndex);
                ImGui::PushID(static_cast<int>(svc.serviceId));
                char row[160];
                std::snprintf(row, sizeof(row), "%d  %s\n%.3f MHz", svc.lcn, svc.name.c_str(), svc.frequencyHz / 1e6);
                if (ImGui::Selectable(row, svc.name == dvbt_.status().playingName, 0, ImVec2(0, 36))) {
                    pendingTvChannel_.clear();
                    requestTvChannel(svc.name);
                    session_.tvChannel = svc.name;
                }
                ImGui::PopID();
                ImGui::PopID();
            }
            if (services.empty()) ImGui::TextDisabled("Scan to list Freeview channels.");
            ImGui::EndChild();
        } else {
            ImGui::BeginChild("analog_channels", ImVec2(0, 0), true);
            const auto& presets = analogTvPresets();
            for (int presetIndex = 0; presetIndex < static_cast<int>(presets.size()); ++presetIndex) {
                const auto& preset = presets[static_cast<size_t>(presetIndex)];
                if (!matchesQuery(preset.name, tvQuery_)) continue;
                ImGui::PushID(presetIndex);
                char row[96];
                std::snprintf(row, sizeof(row), "%s  %.2f MHz", preset.name, preset.visionHz / 1e6);
                if (ImGui::Selectable(row, std::fabs(analog_.visionHz() - preset.visionHz) < 1.0)) analog_.tune(preset.visionHz);
                ImGui::PopID();
            }
            ImGui::EndChild();
        }
        ImGui::EndChild();
        ImGui::SameLine();
    }
    ImGui::BeginChild("tv_stage", ImVec2(0, avail.y), true);
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    if (tvMode_ == 0) {
        if (dvbt_.copyFrame(rgb, w, h)) uploadTvTexture(rgb, w, h, tvTexture_, tvTexW_, tvTexH_);
#ifdef __linux__
        else tvTexW_ = 0;  // no frame for the current channel: do not keep showing the previous picture
#endif
    } else if (analog_.copyFrame(rgb, w, h)) {
        uploadTvTexture(rgb, w, h, analogTexture_, analogTexW_, analogTexH_);
    }
    const unsigned texture = tvMode_ == 0 ? tvTexture_ : analogTexture_;
    const int texW = tvMode_ == 0 ? tvTexW_ : analogTexW_;
    const float canvasW = ImGui::GetContentRegionAvail().x;
    const float canvasH = std::max(180.0f, std::min(canvasW * 9.0f / 16.0f, ImGui::GetContentRegionAvail().y - 88.0f));
    if (texture && texW > 0) {
        ImGui::Image(static_cast<ImTextureID>(texture), ImVec2(canvasW, canvasH));
    } else {
        const ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + canvasW, p.y + canvasH), IM_COL32(8, 10, 14, 255), 6.0f);
        ImGui::Dummy(ImVec2(canvasW, canvasH));
        ImGui::SetCursorScreenPos(ImVec2(p.x + 16.0f, p.y + canvasH * 0.5f - 8.0f));
        ImGui::TextDisabled("Select a channel to open the 16:9 canvas");
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + canvasH + 8.0f));
    }
    auto cfg = radio_.demod();
    float volume = cfg.volume;
    ImGui::SetNextItemWidth(160);
    if (ImGui::SliderFloat("Volume", &volume, 0, 1, "%.2f")) {
        cfg.volume = volume;
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    const bool recording = radio_.audioRecorder().recording();
    if (ImGui::Button(recording ? "Stop record" : "Record")) {
        if (recording) radio_.audioRecorder().stop();
        else radio_.startAudioRecording();
    }
    ImGui::SameLine();
    if (ImGui::Button(tvTheater_ ? "Exit theater" : "Theater")) tvTheater_ = !tvTheater_;
    ImGui::SameLine();
    if (ImGui::Button(tvFullscreen_ ? "Exit fullscreen" : "Fullscreen")) toggleTvFullscreen();
    if (tvMode_ == 0) {
        const auto st = dvbt_.status();
        ImGui::Text("Lock %s   %s   mux %.3f MHz   %s", st.locked ? "yes" : "no",
                    st.playingName.empty() ? "no channel" : st.playingName.c_str(), st.frequencyHz / 1e6,
                    drivers_.status().c_str());
        if (drivers_.switching()) ImGui::TextUnformatted("Switching to DVB-T…");
        if (!st.message.empty()) ImGui::TextWrapped("%s", st.message.c_str());
        if (!st.scanLine.empty()) ImGui::TextWrapped("%s", st.scanLine.c_str());
#ifdef _WIN32
        if (!drivers_.frontendPresent() && !drivers_.switching()) {
            if (ImGui::Button("Launch Zadig (Install WinUSB Driver)")) requestSdrDriver();
        }
#else
        if (!drivers_.frontendPresent() && !drivers_.switching() && ImGui::Button("Switch to DVB-T")) requestDvbDriver();
#endif
    } else {
        ImGui::Text("Analogue  %.3f MHz   %s", analog_.visionHz() / 1e6, analog_.locked() ? "locked" : "searching");
    }
    ImGui::EndChild();
}

void MainWindow::drawRfScannerWorkspace() {
    if (ImGui::RadioButton("Live VFO & Spectrum", rfScannerMode_ == 0)) rfScannerMode_ = 0;
    ImGui::SameLine();
    if (ImGui::RadioButton("Overnight Full-Spectrum Sweep", rfScannerMode_ == 1)) rfScannerMode_ = 1;
    ImGui::Separator();
    if (rfScannerMode_ == 1) {
        drawExplorerTab();
        return;
    }
    drawDriverNotice();
    drawVfo();
    auto cfg = radio_.demod();
    const char* modes[] = {"WFM", "NFM", "AM", "USB", "LSB", "CW"};
    int mode = static_cast<int>(cfg.mode);
    ImGui::SetNextItemWidth(100);
    if (ImGui::Combo("Mode", &mode, modes, 6)) {
        cfg.mode = static_cast<DemodMode>(mode);
        cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    if (ImGui::SliderFloat("Filter", &cfg.bandwidthHz, 200.0f, 250000.0f, "%.0f Hz")) radio_.setDemod(cfg);
    ImGui::SameLine();
    if (ImGui::Checkbox("Squelch", &cfg.squelchEnabled)) radio_.setDemod(cfg);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    if (ImGui::SliderFloat("##sql", &cfg.squelchDb, -90.0f, -20.0f, "%.0f dB")) radio_.setDemod(cfg);
    drawSmeter(radio_.signalDb(), radio_.squelchOpen());
    if (!rfScanStatus_.empty()) {
        ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.62f, 1.0f), "%s", rfScanStatus_.c_str());
    }
    const float spectrumH = std::max(220.0f, ImGui::GetContentRegionAvail().y - 165.0f);
    auto hit = spectrumView_.draw(radio_.spectrum(), radio_.vfoHz(), radio_.demod().bandwidthHz, radio_.demod().mode, view_,
                                  spectrumH);
    if (hit.tuned) {
        const bool wasSweeping = explorer_.running() && !explorer_.paused();
        if (explorer_.running()) explorer_.pause();
        if (!radio_.hardwareConnected() && !sdrDriverHeld()) radio_.autoConnect();
        radio_.setDirectSampling(hit.tunedHz < 24.0e6 ? DirectSampling::QBranch : DirectSampling::Disabled);
        radio_.setVfo(hit.tunedHz, true);
        char msg[128];
        std::snprintf(msg, sizeof(msg), "Tuned to %.4f MHz%s", hit.tunedHz / 1e6,
                      wasSweeping ? " (sweep paused)" : "");
        rfScanStatus_ = msg;
    }
    if (hit.panned) radio_.setVfo(hit.tunedHz, true);
    if (hit.wheelSteps != 0.0f) radio_.setVfo(radio_.vfoHz() + (hit.wheelSteps > 0 ? 12500.0 : -12500.0), true);
    if (hit.bandwidthChanged) {
        cfg.bandwidthHz = hit.bandwidthHz;
        radio_.setDemod(cfg);
    }
    if (ImGui::CollapsingHeader("Digital Decoders")) {
        auto toggles = radio_.decoderToggles();
        if (ImGui::Checkbox("RDS", &toggles.rds)) radio_.setDecoderToggles(toggles);
        ImGui::SameLine();
        if (ImGui::Checkbox("CW", &toggles.cw)) radio_.setDecoderToggles(toggles);
        ImGui::SameLine();
        if (ImGui::Checkbox("POCSAG", &toggles.pocsag)) radio_.setDecoderToggles(toggles);
        ImGui::SameLine();
        if (ImGui::Checkbox("APRS", &toggles.aprs)) radio_.setDecoderToggles(toggles);
        ImGui::SameLine();
        if (ImGui::Checkbox("RTTY", &toggles.rtty)) radio_.setDecoderToggles(toggles);
        ImGui::SameLine();
        if (ImGui::Checkbox("ADS-B", &toggles.adsb)) radio_.setDecoderToggles(toggles);
        ImGui::BeginChild("decoder_msgs", ImVec2(0, 110), true);
        for (const auto& msg : radio_.decodedMessages()) {
            ImGui::Text("%s  %.4f  %s", msg.protocol.c_str(), msg.frequencyHz / 1e6, msg.text.c_str());
        }
        ImGui::EndChild();
    }
}

void MainWindow::drawDatabaseWorkspace() {
    syncExplorerCatalog();
    const int interestingN = explorer_.database().count(RfListKind::Interesting);
    const int unknownN = explorer_.database().count(RfListKind::Unknown);
    const int knownN = explorer_.database().count(RfListKind::Known);
    char labels[5][40];
    std::snprintf(labels[0], sizeof(labels[0]), "Interesting (%d)", interestingN);
    std::snprintf(labels[1], sizeof(labels[1]), "Unknown (%d)", unknownN);
    std::snprintf(labels[2], sizeof(labels[2]), "Known (%d)", knownN);
    std::snprintf(labels[3], sizeof(labels[3]), "Frequency DB");
    std::snprintf(labels[4], sizeof(labels[4]), "Bookmarks");
    for (int i = 0; i < 5; ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        const bool on = databaseTab_ == i;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.32f, 0.42f, 1));
        if (ImGui::Button(labels[i])) databaseTab_ = i;
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
    }
    ImGui::Separator();
    if (databaseTab_ == 3) {
        drawFreqBrowser();
        return;
    }
    if (databaseTab_ == 4) {
        ImGui::SetNextItemWidth(240);
        ImGui::InputText("Search bookmarks", bookmarkQuery_, sizeof(bookmarkQuery_));
        ImGui::BeginChild("bookmark_rows", ImVec2(0, 0), true);
        const auto bookmarks = radio_.bookmarks().search(bookmarkQuery_);
        for (int bookmarkIndex = 0; bookmarkIndex < static_cast<int>(bookmarks.size()); ++bookmarkIndex) {
            const auto& bookmark = bookmarks[static_cast<size_t>(bookmarkIndex)];
            ImGui::PushID(bookmarkIndex);
            ImGui::PushID(bookmark.id.c_str());
            char row[160];
            std::snprintf(row, sizeof(row), "%s   %.4f MHz   %s", bookmark.name.c_str(), bookmark.frequencyHz / 1e6,
                          demodModeName(bookmark.mode));
            if (ImGui::Selectable(row)) listenToFrequency(bookmark.frequencyHz, bookmark.mode, bookmark.bandwidthHz);
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::EndChild();
        return;
    }

    ImGui::SetNextItemWidth(180);
    ImGui::InputText("Search", explorerQuery_, sizeof(explorerQuery_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::InputFloat("Min SNR", &explorerMinSnr_, 0, 0, "%.0f");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    ImGui::InputInt("Min hits", &explorerMinHits_, 0, 0);
    ImGui::SameLine();
    if (ImGui::Button("Export CSV")) {
        explorerExportStatus_ = explorer_.database().exportCsv(configDir() / "rf_explorer_export.csv") ? "CSV exported"
                                                                                                      : "CSV export failed";
    }
    ImGui::SameLine();
    if (ImGui::Button("Export JSON")) {
        explorerExportStatus_ = explorer_.database().exportJson(configDir() / "rf_explorer_export.json") ? "JSON exported"
                                                                                                         : "JSON export failed";
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear DB")) explorerClearConfirm_ = true;
    if (explorerClearConfirm_) ImGui::OpenPopup("Clear RF Explorer database?");
    if (ImGui::BeginPopupModal("Clear RF Explorer database?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        explorerClearConfirm_ = false;
        ImGui::TextUnformatted("This removes every stored signal.");
        if (ImGui::Button("Clear")) {
            explorer_.database().clear();
            explorer_.database().saveAtomic();
            explorerSelected_.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    if (!explorerExportStatus_.empty()) ImGui::TextUnformatted(explorerExportStatus_.c_str());

    RfListFilter filter;
    filter.query = explorerQuery_;
    filter.minSnrDb = explorerMinSnr_;
    filter.minHits = explorerMinHits_;
    filter.sort = static_cast<RfSortKey>(std::clamp(explorerSort_, 0, 5));
    filter.descending = explorerSortDesc_;
    const RfListKind kind = databaseTab_ == 0 ? RfListKind::Interesting
                            : databaseTab_ == 1 ? RfListKind::Unknown
                                                : RfListKind::Known;
    const auto rows = explorer_.database().query(kind, filter);
    const float inspectorW = 340.0f;
    const ImVec2 body = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("db_table", ImVec2(std::max(280.0f, body.x - inspectorW - 8.0f), body.y), true);
    if (ImGui::BeginTable("db_signals", 6,
                          ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                              ImGuiTableFlags_Sortable | ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("Frequency", ImGuiTableColumnFlags_DefaultSort);
        ImGui::TableSetupColumn("Peak SNR");
        ImGui::TableSetupColumn("Hits");
        ImGui::TableSetupColumn("Duty Cycle");
        ImGui::TableSetupColumn("Bandwidth");
        ImGui::TableSetupColumn("Last Seen");
        ImGui::TableHeadersRow();
        if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs()) {
            if (specs->SpecsCount > 0) {
                explorerSort_ = specs->Specs[0].ColumnIndex;
                explorerSortDesc_ = specs->Specs[0].SortDirection == ImGuiSortDirection_Descending;
                specs->SpecsDirty = false;
            }
        }
        for (int rowIndex = 0; rowIndex < static_cast<int>(rows.size()); ++rowIndex) {
            const auto& row = rows[static_cast<size_t>(rowIndex)];
            ImGui::PushID(rowIndex);
            ImGui::PushID(row.id.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            char freq[48];
            std::snprintf(freq, sizeof(freq), "%.4f  %s", row.peakHz / 1e6, row.name.c_str());
            if (ImGui::Selectable(freq, explorerSelected_ == row.id, ImGuiSelectableFlags_SpanAllColumns)) {
                explorerSelected_ = row.id;
            }
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", row.peakSnrDb);
            ImGui::TableNextColumn();
            ImGui::Text("%d", row.hitCount);
            ImGui::TableNextColumn();
            ImGui::Text("%.0f%%", row.dutyCyclePct);
            ImGui::TableNextColumn();
            ImGui::Text("%.1f kHz", row.maxBandwidthKhz);
            ImGui::TableNextColumn();
            ImGui::Text("%lld", static_cast<long long>(row.lastSeenUtc));
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("db_inspector", ImVec2(inspectorW, body.y), true);
    ImGui::TextUnformatted("Signal Inspector");
    drawExplorerInspector();
    ImGui::EndChild();
}

void MainWindow::drawRecordingsWorkspace() {
    ImGui::Text("Folder  %s", radio_.recordingsPath().string().c_str());
    ImGui::SetNextItemWidth(240);
    ImGui::InputText("Search", recordingQuery_, sizeof(recordingQuery_));
    auto wavs = listAudioRecordings(radio_.recordingsPath());
    auto iqs = listIqRecordings(radio_.recordingsPath());
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("rec_list", ImVec2(avail.x * 0.62f, avail.y), true);
    ImGui::TextUnformatted("WAV recordings");
    for (int wavIndex = 0; wavIndex < static_cast<int>(wavs.size()); ++wavIndex) {
        const auto& rec = wavs[static_cast<size_t>(wavIndex)];
        if (!matchesQuery(rec.name, recordingQuery_)) continue;
        ImGui::PushID(wavIndex);
        ImGui::PushID(rec.path.string().c_str());
        if (ImGui::Selectable(rec.name.c_str(), selectedRecording_ == rec.path.string())) {
            selectedRecording_ = rec.path.string();
        }
        if (ImGui::SmallButton("Play")) {
            radio_.audioPlayer().load(rec.path);
            radio_.audioPlayer().play();
            selectedRecording_ = rec.path.string();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton(radio_.audioPlayer().playing() && selectedRecording_ == rec.path.string() ? "Pause" : "Resume")) {
            if (selectedRecording_ != rec.path.string()) {
                radio_.audioPlayer().load(rec.path);
                radio_.audioPlayer().play();
                selectedRecording_ = rec.path.string();
            } else if (radio_.audioPlayer().playing()) {
                radio_.audioPlayer().pause();
            } else {
                radio_.audioPlayer().play();
            }
        }
        ImGui::SameLine();
#ifndef _WIN32
        if (ImGui::SmallButton("Download WAV")) {
            wavDownloadSource_ = rec.path.string();
            const auto dest = defaultWavDownloadPath(rec.path);
            std::snprintf(wavDownloadDest_, sizeof(wavDownloadDest_), "%s", dest.string().c_str());
            wavDownloadOpen_ = true;
            wavDownloadStatus_.clear();
        }
        ImGui::SameLine();
#endif
        if (ImGui::SmallButton("Delete")) std::filesystem::remove(rec.path);
        ImGui::PopID();
        ImGui::PopID();
    }
#ifndef _WIN32
    if (wavDownloadOpen_) ImGui::OpenPopup("Save WAV recording");
    if (ImGui::BeginPopupModal("Save WAV recording", &wavDownloadOpen_, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Save a copy of this WAV. The original recording stays in place.");
        ImGui::TextWrapped("%s", wavDownloadSource_.c_str());
        ImGui::SetNextItemWidth(520);
        ImGui::InputText("Save as", wavDownloadDest_, sizeof(wavDownloadDest_));
        if (ImGui::Button("Use Downloads folder")) {
            const auto dest = defaultWavDownloadPath(wavDownloadSource_);
            std::snprintf(wavDownloadDest_, sizeof(wavDownloadDest_), "%s", dest.string().c_str());
        }
        ImGui::SameLine();
        if (ImGui::Button("Save")) {
            std::string error;
            if (copyWavDownload(wavDownloadSource_, wavDownloadDest_, error)) {
                wavDownloadStatus_ = std::string("Saved copy to ") + wavDownloadDest_;
                wavDownloadOpen_ = false;
                ImGui::CloseCurrentPopup();
            } else {
                wavDownloadStatus_ = error;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) {
            wavDownloadOpen_ = false;
            ImGui::CloseCurrentPopup();
        }
        if (!wavDownloadStatus_.empty()) ImGui::TextWrapped("%s", wavDownloadStatus_.c_str());
        ImGui::EndPopup();
    }
    if (!wavDownloadOpen_ && !wavDownloadStatus_.empty()) {
        ImGui::TextWrapped("%s", wavDownloadStatus_.c_str());
    }
#endif
    if (wavs.empty()) ImGui::TextDisabled("No WAV recordings yet.");
    ImGui::Separator();
    ImGui::TextUnformatted("IQ captures");
    for (int iqIndex = 0; iqIndex < static_cast<int>(iqs.size()); ++iqIndex) {
        const auto& rec = iqs[static_cast<size_t>(iqIndex)];
        if (!matchesQuery(rec.name, recordingQuery_)) continue;
        ImGui::PushID(iqIndex);
        ImGui::PushID(rec.path.string().c_str());
        ImGui::TextUnformatted(rec.name.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Replay IQ in RF Scanner")) {
            if (radio_.loadIqFile(rec.path)) {
                rfScannerMode_ = 0;
                setWorkspace(Workspace::RfScanner);
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Delete")) std::filesystem::remove(rec.path);
        ImGui::PopID();
        ImGui::PopID();
    }
    if (iqs.empty()) ImGui::TextDisabled("No IQ captures yet.");
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("rec_player", ImVec2(0, avail.y), true);
    ImGui::TextUnformatted("Playback");
    if (radio_.audioPlayer().loaded()) {
        ImGui::TextWrapped("%s", radio_.audioPlayer().path().filename().string().c_str());
        if (ImGui::Button(radio_.audioPlayer().playing() ? "Pause" : "Play")) {
            if (radio_.audioPlayer().playing()) radio_.audioPlayer().pause();
            else radio_.audioPlayer().play();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop")) radio_.audioPlayer().stop();
        float progress = static_cast<float>(radio_.audioPlayer().progress());
        if (ImGui::SliderFloat("##seek", &progress, 0.0f, 1.0f)) radio_.audioPlayer().seekFraction(progress);
        ImGui::Text("%.1f / %.1f s", radio_.audioPlayer().positionSec(), radio_.audioPlayer().durationSec());
    } else {
        ImGui::TextDisabled("Select a WAV recording to play it.");
    }
    ImGui::EndChild();
}

void MainWindow::drawStatusWorkspace() {
    drivers_.refresh();
    const auto devices = radio_.devices().listRtlDevices();
    ImGui::TextUnformatted("NESDR SMArt v5");
    if (devices.empty() && !drivers_.donglePresent() && !drivers_.frontendPresent()) {
        ImGui::TextColored(ImVec4(1, 0.45f, 0.4f, 1), "Disconnected");
    } else {
        ImGui::TextColored(ImVec4(0.45f, 0.9f, 0.55f, 1), "Connected");
    }
    for (const auto& device : devices) {
        ImGui::BulletText("%s  %s  serial %s", device.manufacturer.c_str(), device.product.c_str(), device.serial.c_str());
    }
#ifdef _WIN32
    if (devices.empty() && (drivers_.donglePresent() || drivers_.frontendPresent())) {
        ImGui::BulletText("Dongle present  ·  %s",
                          drivers_.libusbReady() ? "WinUSB (unified SDR + DVB-T)"
                                                 : (drivers_.kernelDriverActive() ? "Windows BDA DVB-T driver" : "Windows USB driver"));
    }
    ImGui::Text("Driver  %s", drivers_.libusbReady()
                                  ? "WinUSB (unified SDR + DVB-T)"
                                  : (drivers_.kernelDriverActive() ? "Windows BDA (DVB-T fallback)" : "WinUSB / not bound"));
    ImGui::TextWrapped("%s", drivers_.status().c_str());
    if (ImGui::Button("Launch Zadig (Install WinUSB Driver)")) requestSdrDriver();
    ImGui::TextDisabled("WinUSB (via Zadig) is the only driver needed — powers both Radio/SDR and DVB-T Freeview SD TV.");
#else
    if (devices.empty() && (drivers_.donglePresent() || drivers_.frontendPresent())) {
        ImGui::BulletText("Dongle present  ·  tuner held by %s",
                          drivers_.dvbHoldsDongle() ? "dvb_usb_rtl28xxu"
                                                    : (drivers_.libusbReady() ? "libusb (unified SDR + DVB-T)" : "kernel driver"));
    }
    ImGui::Text("Driver owner  %s", drivers_.dvbHoldsDongle() ? "dvb_usb_rtl28xxu"
                                                              : (drivers_.libusbReady() ? "libusb (unified SDR + DVB-T)" : "librtlsdr"));
    ImGui::TextWrapped("%s", drivers_.status().c_str());
    if (ImGui::Button("Detach DVB driver")) requestSdrDriver();
    ImGui::SameLine();
    if (ImGui::Button("Reattach DVB driver")) requestDvbDriver();
    ImGui::TextDisabled("Driver handoff stays in-process. No password prompt.");
#endif

    ImGui::Separator();
    ImGui::TextUnformatted("Region");
    const Region regions[] = {Region::UkEu, Region::UsNa, Region::All};
    for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        if (ImGui::RadioButton(regionName(regions[i]), radio_.region() == regions[i])) {
            applyRegion(regions[i]);
            amStepKhz_ = regions[i] == Region::UsNa ? 10 : 9;
        }
        ImGui::PopID();
    }

    ImGui::Separator();
    bool gainAuto = radio_.gainAuto();
    if (ImGui::Checkbox("Auto gain", &gainAuto)) radio_.setGainAuto(gainAuto);
    bool agc = radio_.rtlAgc();
    ImGui::SameLine();
    if (ImGui::Checkbox("RTL AGC", &agc)) radio_.setRtlAgc(agc);
    float gain = radio_.gainDb();
    if (ImGui::SliderFloat("RF gain", &gain, 0.0f, 50.0f, "%.1f dB")) radio_.setGainDb(gain);
    int ppm = radio_.ppm();
    if (ImGui::SliderInt("PPM", &ppm, -50, 50)) radio_.setPpm(ppm);
    auto spec = radio_.spectrumConfig();
    if (ImGui::SliderInt("FFT size", &spec.fftSize, 1024, 8192)) radio_.setSpectrumConfig(spec);

    ImGui::Separator();
    auto outs = audio_.listPlaybackDevices();
    if (!outs.empty()) {
        std::vector<const char*> names;
        names.reserve(outs.size());
        for (auto& device : outs) {
            if (device.name.empty()) device.name = "Default output";
            names.push_back(device.name.c_str());
        }
        if (audioDevice_ < 0 || audioDevice_ >= static_cast<int>(names.size())) {
            audioDevice_ = audio_.currentDevice();
            if (audioDevice_ < 0 || audioDevice_ >= static_cast<int>(names.size())) audioDevice_ = 0;
        }
        ImGui::SetNextItemWidth(280);
        if (ImGui::Combo("Audio output", &audioDevice_, names.data(), static_cast<int>(names.size()))) {
            audio_.stop();
            audio_.start(audioDevice_, [this](float* out, size_t n) { return pullOutputAudio(out, n); });
        }
    } else {
        ImGui::TextUnformatted("Audio output  default device");
    }
    auto cfg = radio_.demod();
    if (ImGui::SliderFloat("Master volume", &cfg.volume, 0.0f, 1.0f, "%.2f")) radio_.setDemod(cfg);
    ImGui::Text("Recordings  %s", radio_.recordingsPath().string().c_str());

    ImGui::Separator();
    ImGui::TextUnformatted("Diagnostic log");
    ImGui::BeginChild("diag", ImVec2(0, 0), true);
    if (diagnosticLog_.empty()) {
        ImGui::TextUnformatted(radio_.hardwareConnected() ? "NESDR connected" : "NESDR disconnected");
    }
    for (const auto& line : diagnosticLog_) ImGui::TextUnformatted(line.c_str());
    ImGui::EndChild();
}

}  // namespace nesdr
