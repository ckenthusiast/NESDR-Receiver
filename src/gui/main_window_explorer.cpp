#include "gui/main_window.hpp"

#include "util/paths.hpp"
#include "util/types.hpp"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace nesdr {
namespace {

ImVec4 markerColor(const RfExplorerSignal& signal) {
    if (RfExplorerDatabase::isInteresting(signal)) return ImVec4(0.35f, 0.85f, 0.95f, 1.0f);
    if (signal.known) return ImVec4(0.40f, 0.86f, 0.48f, 1.0f);
    return ImVec4(0.96f, 0.72f, 0.28f, 1.0f);
}

void formatElapsed(double seconds, char* out, size_t n) {
    const int total = std::max(0, static_cast<int>(seconds));
    const int h = total / 3600;
    const int m = (total % 3600) / 60;
    const int s = total % 60;
    std::snprintf(out, n, "%02d:%02d:%02d", h, m, s);
}

}  // namespace

bool MainWindow::explorerOwnsDongle() const {
    return explorer_.holdsHardware() || (explorer_.running() && !explorer_.paused());
}

void MainWindow::syncExplorerCatalog() {
    explorer_.database().setCatalog(&radio_.freqDb(), radio_.region(), radio_.bookmarks().all(), civilian_.stations());
}

void MainWindow::releaseDongleForExplorer() {
    if (dab_.active()) leaveDabTab();
    if (tvSession_ || workspace_ == Workspace::Tv) leaveTvTab();
    tvSession_ = false;
    dvbt_.stopPlayback();
    dvbt_.stopScan();
    analog_.leave();
    dab_.leave();
    radio_.stopScanner();
    radio_.stopSeekScan();
    radio_.stopAutomation();
    radio_.releaseHardware();
    radio_.setHotplugPaused(true);
    sourceIndex_ = 0;
}

void MainWindow::startExplorerScan() {
    syncExplorerCatalog();
    RfExplorerConfig cfg = explorer_.config();
    cfg.preset = static_cast<RfRangePreset>(explorerPreset_);
    if (cfg.preset == RfRangePreset::Custom) {
        cfg.startHz = std::atof(explorerStartMhz_) * 1.0e6;
        cfg.endHz = std::atof(explorerEndMhz_) * 1.0e6;
    }
    cfg.fftSize = explorerFft_;
    cfg.dwellFrames = explorerDwell_;
    cfg.snrThresholdDb = explorerSnr_;
    cfg.usableFraction = explorerOverlap_;
    cfg.continuous = explorerContinuous_;
    cfg.ppm = radio_.ppm();
    explorer_.setConfig(cfg);

    if (sdrDriverHeld() || drivers_.dvbHoldsDongle() || drivers_.frontendPresent()) {
        explorerStartPending_ = true;
        requestSdrDriver();
        return;
    }
    releaseDongleForExplorer();
    if (!explorer_.start()) {
        radio_.setHotplugPaused(false);
        radio_.autoConnect();
    }
}

void MainWindow::drawExplorerOverview() {
    const RfSpectrumOverview overview = explorer_.database().overview();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float height = 168.0f;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("rf_overview", ImVec2(avail.x, height));
    const bool hovered = ImGui::IsItemHovered();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 maxp(origin.x + avail.x, origin.y + height);
    draw->AddRectFilled(origin, maxp, IM_COL32(12, 16, 22, 255));
    draw->AddRect(origin, maxp, IM_COL32(48, 62, 78, 255));

    const int bins = static_cast<int>(overview.maxHoldDb.size());
    if (bins > 1 && overview.endHz > overview.startHz) {
        float dbMin = -20.0f;
        float dbMax = -120.0f;
        for (float v : overview.maxHoldDb) {
            dbMin = std::min(dbMin, v);
            dbMax = std::max(dbMax, v);
        }
        if (dbMax - dbMin < 20.0f) dbMax = dbMin + 20.0f;
        auto yFor = [&](float db) {
            const float t = std::clamp((db - dbMin) / (dbMax - dbMin), 0.0f, 1.0f);
            return maxp.y - 8.0f - t * (height - 22.0f);
        };
        auto xFor = [&](double hz) {
            const double t = (hz - overview.startHz) / (overview.endHz - overview.startHz);
            return origin.x + static_cast<float>(std::clamp(t, 0.0, 1.0)) * avail.x;
        };

        for (int i = 1; i < bins; ++i) {
            const float x0 = origin.x + avail.x * static_cast<float>(i - 1) / static_cast<float>(bins - 1);
            const float x1 = origin.x + avail.x * static_cast<float>(i) / static_cast<float>(bins - 1);
            if (i < static_cast<int>(overview.averageDb.size())) {
                draw->AddLine(ImVec2(x0, yFor(overview.averageDb[static_cast<size_t>(i - 1)])),
                              ImVec2(x1, yFor(overview.averageDb[static_cast<size_t>(i)])), IM_COL32(70, 110, 150, 180));
            }
            draw->AddLine(ImVec2(x0, yFor(overview.maxHoldDb[static_cast<size_t>(i - 1)])),
                          ImVec2(x1, yFor(overview.maxHoldDb[static_cast<size_t>(i)])), IM_COL32(120, 196, 230, 230));
        }

        const auto signals = explorer_.database().signals();
        for (const auto& signal : signals) {
            const float x = xFor(signal.peakHz);
            const ImVec4 col = markerColor(signal);
            draw->AddLine(ImVec2(x, origin.y + 4.0f), ImVec2(x, maxp.y - 4.0f),
                          IM_COL32(static_cast<int>(col.x * 255), static_cast<int>(col.y * 255),
                                   static_cast<int>(col.z * 255), 180));
        }

        if (hovered) {
            const float mx = ImGui::GetIO().MousePos.x;
            const double t = std::clamp(static_cast<double>((mx - origin.x) / std::max(1.0f, avail.x)), 0.0, 1.0);
            const double hz = overview.startHz + t * (overview.endHz - overview.startHz);
            const int bin = std::clamp(static_cast<int>(t * (bins - 1)), 0, bins - 1);
            draw->AddLine(ImVec2(mx, origin.y + 2.0f), ImVec2(mx, maxp.y - 2.0f), IM_COL32(230, 238, 248, 150), 1.0f);

            const RfExplorerSignal* nearSig = nullptr;
            float bestPx = 10.0f;
            for (const auto& signal : signals) {
                const float px = std::fabs(xFor(signal.peakHz) - mx);
                if (px <= bestPx) {
                    bestPx = px;
                    nearSig = &signal;
                }
            }

            ImGui::BeginTooltip();
            if (nearSig) {
                ImGui::Text("Click to tune to %s (%.4f MHz, %s)",
                            nearSig->name.empty() ? "Signal" : nearSig->name.c_str(),
                            nearSig->peakHz / 1e6,
                            nearSig->recommendedMode.empty() ? "NFM" : nearSig->recommendedMode.c_str());
            } else {
                ImGui::Text("Click to tune to %.4f MHz", hz / 1e6);
            }
            ImGui::Text("Max-hold %.1f dB   Average %.1f dB", overview.maxHoldDb[static_cast<size_t>(bin)],
                        bin < static_cast<int>(overview.averageDb.size()) ? overview.averageDb[static_cast<size_t>(bin)]
                                                                          : -140.0f);
            ImGui::EndTooltip();

            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                if (nearSig) {
                    explorerSelected_ = nearSig->id;
                    tuneExplorerSignal(*nearSig);
                } else {
                    RfExplorerSignal clicked;
                    clicked.peakHz = hz;
                    if (hz >= 87.5e6 && hz <= 108.0e6) {
                        clicked.recommendedMode = "WFM";
                        clicked.recommendedBandwidthHz = 180000.0f;
                    } else if ((hz >= 108.0e6 && hz <= 137.0e6) || (hz >= 225.0e6 && hz <= 400.0e6) || hz < 30.0e6) {
                        clicked.recommendedMode = "AM";
                        clicked.recommendedBandwidthHz = 10000.0f;
                    } else {
                        clicked.recommendedMode = "NFM";
                        clicked.recommendedBandwidthHz = 12500.0f;
                    }
                    tuneExplorerSignal(clicked);
                }
            }
        }

        char left[32];
        char right[32];
        std::snprintf(left, sizeof(left), "%.1f MHz", overview.startHz / 1e6);
        std::snprintf(right, sizeof(right), "%.1f MHz", overview.endHz / 1e6);
        draw->AddText(ImVec2(origin.x + 6.0f, maxp.y - 16.0f), IM_COL32(170, 184, 198, 255), left);
        const ImVec2 rightSize = ImGui::CalcTextSize(right);
        draw->AddText(ImVec2(maxp.x - rightSize.x - 6.0f, maxp.y - 16.0f), IM_COL32(170, 184, 198, 255), right);
        char top[32];
        std::snprintf(top, sizeof(top), "%.0f dB", dbMax);
        draw->AddText(ImVec2(origin.x + 6.0f, origin.y + 4.0f), IM_COL32(170, 184, 198, 255), top);
    } else {
        draw->AddText(ImVec2(origin.x + 10.0f, origin.y + 12.0f), IM_COL32(170, 184, 198, 255),
                      "Panoramic max-hold appears after the first live hop");
    }
}

void MainWindow::drawExplorerInspector() {
    RfExplorerSignal signal;
    if (explorerSelected_.empty() || !explorer_.database().signalById(explorerSelected_, signal)) {
        ImGui::TextDisabled("Select a signal to inspect it.");
        return;
    }
    ImGui::Text("%.6f MHz", signal.peakHz / 1e6);
    ImGui::Text("Centroid %.6f MHz", signal.centroidHz / 1e6);
    ImGui::TextWrapped("%s", signal.name.c_str());
    if (!signal.service.empty()) ImGui::TextWrapped("%s", signal.service.c_str());
    ImGui::Text("%s", signal.known ? "Known" : "Unknown");
    ImGui::Text("Shape  %s", signal.shape.c_str());
    ImGui::Text("Bandwidth  %.2f kHz", signal.maxBandwidthKhz);
    ImGui::Text("Peak SNR  %.1f dB    Avg %.1f dB", signal.peakSnrDb, signal.avgSnrDb);
    ImGui::Text("Hits %d    Duty %.0f%%", signal.hitCount, signal.dutyCyclePct);
    ImGui::Text("Sweeps seen %d / %d", signal.sweepsSeen, signal.totalSweepsAtFreq);
    if (!signal.interestingReason.empty()) {
        ImGui::TextColored(ImVec4(0.45f, 0.88f, 0.95f, 1), "%s", signal.interestingReason.c_str());
    }
    if (!signal.bandExplanation.empty()) ImGui::TextWrapped("%s", signal.bandExplanation.c_str());

    if (!signal.recentSnrHistory.empty()) {
        ImGui::PlotLines("##snr", signal.recentSnrHistory.data(), static_cast<int>(signal.recentSnrHistory.size()), 0,
                         "SNR history", 0.0f, std::max(30.0f, signal.peakSnrDb + 4.0f), ImVec2(-1, 48));
    }

    if (explorerEditId_ != signal.id) {
        explorerEditId_ = signal.id;
        std::snprintf(explorerName_, sizeof(explorerName_), "%s", signal.name.c_str());
        std::snprintf(explorerNotes_, sizeof(explorerNotes_), "%s", signal.notes.c_str());
    }
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("Label", explorerName_, sizeof(explorerName_));
    ImGui::InputTextMultiline("Notes", explorerNotes_, sizeof(explorerNotes_), ImVec2(-1, 54));
    if (ImGui::Button("Save label")) {
        explorer_.database().setNotes(signal.id, explorerNotes_);
        if (signal.known) explorer_.database().markKnown(signal.id, explorerName_, explorerNotes_);
    }
    if (ImGui::Button(signal.starred ? "Unstar" : "Interesting")) explorer_.database().star(signal.id, !signal.starred);
    ImGui::SameLine();
    if (ImGui::Button("Dismiss")) explorer_.database().dismissInteresting(signal.id, true);
    if (ImGui::Button("Move to Known")) explorer_.database().markKnown(signal.id, explorerName_, explorerNotes_);
    ImGui::SameLine();
    if (ImGui::Button("Move to Unknown")) explorer_.database().markUnknown(signal.id);
    if (ImGui::Button("Add Bookmark")) {
        Bookmark bookmark;
        bookmark.name = explorerName_[0] ? explorerName_ : signal.name;
        bookmark.frequencyHz = signal.peakHz;
        bookmark.mode = demodModeFromName(signal.recommendedMode);
        bookmark.bandwidthHz = signal.recommendedBandwidthHz;
        bookmark.notes = explorerNotes_;
        bookmark.group = "RF Explorer";
        radio_.bookmarks().add(bookmark);
        radio_.bookmarks().save(bookmarksPath());
        syncExplorerCatalog();
    }
    if (ImGui::Button("Tune & Listen")) tuneExplorerSignal(signal);
}

void MainWindow::tuneExplorerSignal(const RfExplorerSignal& signal) {
    const bool wasRunning = explorer_.running() && !explorer_.paused();
    if (explorer_.running()) explorer_.pause();
    char msg[160];
    if (!signal.name.empty()) {
        std::snprintf(msg, sizeof(msg), "Tuned to %s (%.4f MHz)%s", signal.name.c_str(), signal.peakHz / 1e6,
                      wasRunning ? " (sweep paused)" : "");
    } else {
        std::snprintf(msg, sizeof(msg), "Tuned to %.4f MHz%s", signal.peakHz / 1e6,
                      wasRunning ? " (sweep paused)" : "");
    }
    rfScanStatus_ = msg;
    // The worker releases the dongle on pause. Reconnect on the next ticks.
    explorerTunePending_ = true;
    pendingExplorerTune_ = signal;
}

void MainWindow::applyExplorerTune() {
    if (!explorerTunePending_) return;
    if (explorer_.holdsHardware()) return;
    explorerTunePending_ = false;
    if (dab_.active()) leaveDabTab();
    if (tvSession_ || workspace_ == Workspace::Tv) leaveTvTab();
    tvSession_ = false;
    radio_.setHotplugPaused(false);
    if (!radio_.hardwareConnected()) radio_.autoConnect();
    rfScannerMode_ = 0;
    listenToFrequency(pendingExplorerTune_.peakHz, demodModeFromName(pendingExplorerTune_.recommendedMode),
                      pendingExplorerTune_.recommendedBandwidthHz);
}

void MainWindow::drawExplorerTab() {
    syncExplorerCatalog();
    applyExplorerTune();

    const RfExplorerStatus st = explorer_.status();
    const char* presets[] = {"Full Native (24-1766 MHz)", "Full + HF (0.5-1766 MHz)", "HF Shortwave (0.5-24 MHz)",
                             "VHF (30-300 MHz)", "UHF (300-1000 MHz)", "L-Band (1000-1766 MHz)",
                             "Custom MHz range"};
    ImGui::SetNextItemWidth(280);
    ImGui::Combo("Range", &explorerPreset_, presets, 7);
    if (explorerPreset_ == 6) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        ImGui::InputText("Start MHz", explorerStartMhz_, sizeof(explorerStartMhz_));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        ImGui::InputText("Stop MHz", explorerEndMhz_, sizeof(explorerEndMhz_));
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::SliderFloat("SNR dB", &explorerSnr_, 4.0f, 30.0f, "%.0f");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    const char* ffts[] = {"2048", "4096", "8192"};
    int fftIndex = explorerFft_ == 2048 ? 0 : explorerFft_ == 8192 ? 2 : 1;
    if (ImGui::Combo("FFT", &fftIndex, ffts, 3)) explorerFft_ = fftIndex == 0 ? 2048 : fftIndex == 2 ? 8192 : 4096;
    ImGui::SameLine();
    ImGui::SetNextItemWidth(90);
    ImGui::SliderInt("Dwell", &explorerDwell_, 8, 64);
    ImGui::Checkbox("Continuous Overnight", &explorerContinuous_);
    ImGui::SameLine();
    if (!st.running && ImGui::Button("Start Overnight Scan")) startExplorerScan();
    if (st.running && !st.paused && ImGui::Button("Pause")) explorer_.pause();
    if (st.running && st.paused && ImGui::Button("Resume")) {
        releaseDongleForExplorer();
        explorer_.resume();
    }
    ImGui::SameLine();
    if (st.running && ImGui::Button("Stop")) {
        explorer_.stop();
        radio_.setHotplugPaused(watchingDvbt());
        if (!watchingDvbt()) radio_.autoConnect();
    }

    char elapsed[16];
    formatElapsed(st.elapsedSec, elapsed, sizeof(elapsed));
    ImGui::ProgressBar(st.progress, ImVec2(-1, 0));
    const int passNumber = st.running ? st.sweepCount + 1 : st.sweepCount;
    ImGui::Text("Pass #%d  |  %.3f MHz  |  %s elapsed  |  Known: %d | Unknown: %d | Interesting: %d", passNumber,
                st.currentHz / 1e6, elapsed, explorer_.database().count(RfListKind::Known),
                explorer_.database().count(RfListKind::Unknown), explorer_.database().count(RfListKind::Interesting));
    if (!st.message.empty()) ImGui::TextWrapped("%s", st.message.c_str());
    if (!radio_.hardwareConnected() && !explorerOwnsDongle() && !st.running) {
        ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.35f, 1), "Connect NESDR SMArt v5. RF Explorer records live hardware only.");
    }

    ImGui::Separator();
    if (!rfScanStatus_.empty()) {
        ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.62f, 1.0f), "%s", rfScanStatus_.c_str());
    }
    ImGui::TextUnformatted("Max-hold / average spectrum (click anywhere or any finding below to tune in)");
    drawExplorerOverview();

    ImGui::SetNextItemWidth(180);
    ImGui::InputText("Search", explorerQuery_, sizeof(explorerQuery_));
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::InputFloat("Min SNR", &explorerMinSnr_, 0, 0, "%.0f");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    ImGui::InputInt("Min hits", &explorerMinHits_, 0, 0);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::InputFloat("Min kHz", &explorerMinBw_, 0, 0, "%.1f");
    ImGui::SameLine();
    const char* sorts[] = {"Frequency", "Peak SNR", "Hits", "Duty Cycle", "Bandwidth", "Last Seen"};
    ImGui::SetNextItemWidth(120);
    ImGui::Combo("Sort", &explorerSort_, sorts, 6);
    ImGui::SameLine();
    ImGui::Checkbox("Desc", &explorerSortDesc_);
    ImGui::SameLine();
    if (ImGui::Button("Export CSV")) {
        const auto path = configDir() / "rf_explorer_export.csv";
        explorerExportStatus_ = explorer_.database().exportCsv(path) ? path.string() : "CSV export failed";
    }
    ImGui::SameLine();
    if (ImGui::Button("Export JSON")) {
        const auto path = configDir() / "rf_explorer_export.json";
        explorerExportStatus_ = explorer_.database().exportJson(path) ? path.string() : "JSON export failed";
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear Database")) explorerClearConfirm_ = true;
    if (explorerClearConfirm_) {
        ImGui::OpenPopup("Clear RF Explorer database?");
        explorerClearConfirm_ = false;
    }
    if (ImGui::BeginPopupModal("Clear RF Explorer database?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("This removes every stored signal and the panoramic overview.");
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
    if (!explorerExportStatus_.empty()) ImGui::TextWrapped("%s", explorerExportStatus_.c_str());

    if (!explorerNotesLoaded_) {
        const std::string notes = explorer_.database().sessionNotes();
        std::snprintf(explorerSessionNotes_, sizeof(explorerSessionNotes_), "%s", notes.c_str());
        explorerNotesLoaded_ = true;
    }
    ImGui::TextUnformatted("Session notes");
    ImGui::SetNextItemWidth(-1);
    if (ImGui::InputText("##session_notes", explorerSessionNotes_, sizeof(explorerSessionNotes_))) {
        explorer_.database().setSessionNotes(explorerSessionNotes_);
    }

    const int knownN = explorer_.database().count(RfListKind::Known);
    const int unknownN = explorer_.database().count(RfListKind::Unknown);
    const int interestingN = explorer_.database().count(RfListKind::Interesting);
    const int allN = explorer_.database().count(RfListKind::All);
    char interestingLabel[40];
    char unknownLabel[40];
    char knownLabel[40];
    char allLabel[40];
    std::snprintf(interestingLabel, sizeof(interestingLabel), "Interesting (%d)", interestingN);
    std::snprintf(unknownLabel, sizeof(unknownLabel), "Unknown (%d)", unknownN);
    std::snprintf(knownLabel, sizeof(knownLabel), "Known (%d)", knownN);
    std::snprintf(allLabel, sizeof(allLabel), "All (%d)", allN);

    RfListFilter filter;
    filter.query = explorerQuery_;
    filter.minSnrDb = explorerMinSnr_;
    filter.minHits = explorerMinHits_;
    filter.minBandwidthKhz = explorerMinBw_;
    filter.sort = static_cast<RfSortKey>(std::clamp(explorerSort_, 0, 5));
    filter.descending = explorerSortDesc_;

    const float inspectorW = 300.0f;
    const ImVec2 body = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("rf_lists", ImVec2(std::max(280.0f, body.x - inspectorW - 8.0f), body.y), true);
    if (ImGui::BeginTabBar("rf_lists_tabs")) {
        const char* labels[] = {interestingLabel, unknownLabel, knownLabel, allLabel};
        const RfListKind kinds[] = {RfListKind::Interesting, RfListKind::Unknown, RfListKind::Known, RfListKind::All};
        for (int t = 0; t < 4; ++t) {
            if (!ImGui::BeginTabItem(labels[t])) continue;
            explorerList_ = t;
            const auto rows = explorer_.database().query(kinds[t], filter);
            if (ImGui::BeginTable("rf_table", 8,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable |
                                      ImGuiTableFlags_SizingStretchProp)) {
                ImGui::TableSetupColumn("MHz");
                ImGui::TableSetupColumn("Name");
                ImGui::TableSetupColumn("Shape");
                ImGui::TableSetupColumn("kHz");
                ImGui::TableSetupColumn("SNR");
                ImGui::TableSetupColumn("Hits");
                ImGui::TableSetupColumn("Duty");
                ImGui::TableSetupColumn("Note");
                ImGui::TableHeadersRow();
                for (int rowIndex = 0; rowIndex < static_cast<int>(rows.size()); ++rowIndex) {
                    const auto& row = rows[static_cast<size_t>(rowIndex)];
                    ImGui::PushID(rowIndex);
                    ImGui::PushID(row.id.c_str());
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    const bool selected = explorerSelected_ == row.id;
                    char freq[32];
                    std::snprintf(freq, sizeof(freq), "%.4f", row.peakHz / 1e6);
                    if (ImGui::Selectable(freq, selected, ImGuiSelectableFlags_SpanAllColumns)) {
                        explorerSelected_ = row.id;
                        tuneExplorerSignal(row);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Click to tune to %.4f MHz (%s)", row.peakHz / 1e6,
                                          row.recommendedMode.empty() ? "NFM" : row.recommendedMode.c_str());
                    }
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(row.name.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(row.shape.c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%.1f", row.maxBandwidthKhz);
                    ImGui::TableNextColumn();
                    ImGui::Text("%.1f", row.peakSnrDb);
                    ImGui::TableNextColumn();
                    ImGui::Text("%d", row.hitCount);
                    ImGui::TableNextColumn();
                    ImGui::Text("%.0f%%", row.dutyCyclePct);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(row.known ? row.service.c_str() : row.interestingReason.c_str());
                    if (!row.known && kinds[t] == RfListKind::Unknown) {
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Identify")) {
                            explorerSelected_ = row.id;
                            explorerEditId_.clear();
                        }
                        ImGui::SameLine();
                        if (ImGui::SmallButton(row.starred ? "Unstar" : "Interesting")) {
                            explorer_.database().star(row.id, !row.starred);
                        }
                    }
                    ImGui::PopID();
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("rf_inspector", ImVec2(inspectorW, body.y), true);
    ImGui::TextUnformatted("Signal Inspector");
    ImGui::Separator();
    drawExplorerInspector();
    ImGui::EndChild();
}

}  // namespace nesdr
