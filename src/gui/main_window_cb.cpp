#include "gui/main_window.hpp"

#include "radio/cb_channels.hpp"
#include "util/paths.hpp"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace nesdr {

namespace {

CbPlan currentCbPlan(int planIndex, Region region) {
    const auto plans = cbPlansFor(region);
    if (planIndex < 0 || planIndex >= static_cast<int>(plans.size())) return defaultCbPlan(region);
    return plans[static_cast<size_t>(planIndex)];
}

int planIndexFor(CbPlan plan, Region region) {
    const auto plans = cbPlansFor(region);
    for (int i = 0; i < static_cast<int>(plans.size()); ++i) {
        if (plans[static_cast<size_t>(i)] == plan) return i;
    }
    return 0;
}

}  // namespace

void MainWindow::rememberCbDemod() {
    const auto cfg = radio_.demod();
    if (!cbModeAllowed(cfg.mode)) return;
    cbMode_ = cfg.mode;
    cbBandwidthHz_ = cfg.bandwidthHz > 0.0f ? cfg.bandwidthHz : defaultCbBandwidth(cfg.mode, radio_.region());
}

void MainWindow::tuneCbChannel(int channel, bool keepMode) {
    const Region region = radio_.region();
    const CbPlan plan = currentCbPlan(cbPlan_, region);
    const auto channels = cbChannels(plan);
    const CbChannel* ch = findCbChannel(channels, channel);
    if (!ch) ch = findCbChannel(channels, 19);
    if (!ch) return;

    cbChannel_ = ch->number;
    cbHz_ = ch->frequencyHz;
    radio_.setDirectSampling(DirectSampling::Disabled);
    radio_.setVfo(ch->frequencyHz, true);

    auto cfg = radio_.demod();
    if (!keepMode || !cbModeAllowed(cfg.mode)) {
        cfg.mode = defaultCbMode(region);
        cfg.bandwidthHz = defaultCbBandwidth(cfg.mode, region);
    }
    radio_.setDemod(cfg);
}

void MainWindow::tickCbScan() {
    if (!cbScanning_ || workspace_ != Workspace::Cb) return;
    if (!radio_.hardwareConnected() && radio_.sourceKind() != SourceKind::IqFile) {
        cbScanning_ = false;
        cbScanStatus_ = "Connect NESDR SMArt v5 or play an IQ file to scan.";
        return;
    }
    const double now = ImGui::GetTime();
    if (now < cbScanHoldUntil_) return;

    auto cfg = radio_.demod();
    if (cfg.squelchEnabled && radio_.squelchOpen() && radio_.signalDb() >= cfg.squelchDb) {
        cbScanning_ = false;
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Stopped on activity  ·  channel %d", cbChannel_);
        cbScanStatus_ = msg;
        return;
    }

    const int next = cbChannel_ >= 40 ? 1 : cbChannel_ + 1;
    tuneCbChannel(next, true);
    cbScanHoldUntil_ = now + 0.40;
    char msg[80];
    std::snprintf(msg, sizeof(msg), "Scanning CB channels  ·  channel %d", cbChannel_);
    cbScanStatus_ = msg;
}

void MainWindow::drawCbWorkspace() {
    drawDriverNotice();
    const Region region = radio_.region();
    const auto plans = cbPlansFor(region);
    if (cbPlan_ < 0 || cbPlan_ >= static_cast<int>(plans.size())) cbPlan_ = planIndexFor(defaultCbPlan(region), region);
    const CbPlan plan = currentCbPlan(cbPlan_, region);
    const auto channels = cbChannels(plan);
    if (const CbChannel* tuned = cbChannelForFrequency(channels, radio_.vfoHz())) {
        cbChannel_ = tuned->number;
        cbHz_ = tuned->frequencyHz;
    }

    const float listW = 360.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("cb_stage", ImVec2(std::max(360.0f, avail.x - listW - 8.0f), avail.y), true);
    ImGui::TextDisabled("Citizens band  ·  receive only  ·  %s", regionName(region));
    ImGui::TextDisabled("Channel 9 emergency  ·  Channel 19 highway");

    for (int i = 0; i < static_cast<int>(plans.size()); ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        const bool on = cbPlan_ == i;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.34f, 0.44f, 1));
        if (ImGui::Button(cbPlanLabel(plans[static_cast<size_t>(i)], region))) {
            cbPlan_ = i;
            cbScanning_ = false;
            tuneCbChannel(cbChannel_, true);
        }
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
    }

    auto cfg = radio_.demod();
    const char* modes[] = {"AM", "FM", "USB", "LSB"};
    int modeIdx = 1;
    if (cfg.mode == DemodMode::AM) modeIdx = 0;
    else if (cfg.mode == DemodMode::NFM) modeIdx = 1;
    else if (cfg.mode == DemodMode::USB) modeIdx = 2;
    else if (cfg.mode == DemodMode::LSB) modeIdx = 3;
    ImGui::SetNextItemWidth(90);
    if (ImGui::Combo("Mode", &modeIdx, modes, 4)) {
        cfg.mode = modeIdx == 0   ? DemodMode::AM
                   : modeIdx == 1 ? DemodMode::NFM
                   : modeIdx == 2 ? DemodMode::USB
                                  : DemodMode::LSB;
        cfg.bandwidthHz = defaultCbBandwidth(cfg.mode, region);
        radio_.setDemod(cfg);
        rememberCbDemod();
    }
    ImGui::SameLine();
    if (ImGui::Button("Ch -")) {
        cbScanning_ = false;
        tuneCbChannel(cbChannel_ <= 1 ? 40 : cbChannel_ - 1, true);
    }
    ImGui::SameLine();
    if (ImGui::Button("Ch +")) {
        cbScanning_ = false;
        tuneCbChannel(cbChannel_ >= 40 ? 1 : cbChannel_ + 1, true);
    }
    ImGui::SameLine();
    if (cbScanning_) {
        if (ImGui::Button("Stop scan")) {
            cbScanning_ = false;
            cbScanStatus_ = "Scan stopped";
        }
    } else if (ImGui::Button("Scan CB")) {
        cfg = radio_.demod();
        cfg.squelchEnabled = true;
        radio_.setDemod(cfg);
        cbScanning_ = true;
        cbScanHoldUntil_ = ImGui::GetTime() + 0.45;
        cbScanStatus_ = "Scanning CB channels";
    }

    if (fontVfo_) ImGui::PushFont(fontVfo_);
    ImGui::Text("CH %02d", cbChannel_);
    if (fontVfo_) ImGui::PopFont();
    ImGui::SameLine();
    ImGui::Text("%.5f MHz", radio_.vfoHz() / 1e6);
    if (const CbChannel* ch = findCbChannel(channels, cbChannel_)) {
        if (!ch->note.empty()) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.35f, 1), "%s", ch->note.c_str());
        }
    }
    if (!cbScanStatus_.empty()) ImGui::TextDisabled("%s", cbScanStatus_.c_str());

    cfg = radio_.demod();
    ImGui::SetNextItemWidth(220);
    if (ImGui::SliderFloat("##cb_bw", &cfg.bandwidthHz, 200.0f, 15000.0f, "")) {
        radio_.setDemod(cfg);
        rememberCbDemod();
    }
    ImGui::SameLine();
    ImGui::Text("Bandwidth  %.0f Hz", cfg.bandwidthHz);
    bool squelch = cfg.squelchEnabled;
    if (ImGui::Checkbox("Squelch", &squelch)) {
        cfg.squelchEnabled = squelch;
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(180);
    if (ImGui::SliderFloat("##cb_sql", &cfg.squelchDb, -90.0f, -20.0f, "")) radio_.setDemod(cfg);
    ImGui::SameLine();
    ImGui::Text("%.0f dB", cfg.squelchDb);
    bool agc = cfg.agc;
    ImGui::SameLine();
    if (ImGui::Checkbox("AGC", &agc)) {
        cfg.agc = agc;
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    if (ImGui::SliderFloat("##cb_agc", &cfg.agcSpeed, 0.0f, 1.0f, "")) radio_.setDemod(cfg);
    ImGui::SameLine();
    ImGui::Text("AGC speed  %.2f", cfg.agcSpeed);

    drawSmeter(radio_.signalDb(), radio_.squelchOpen());
    ImGui::TextDisabled("27 MHz uses the R820T2/R860 tuner, above the 24 MHz direct-sampling range.");

    const bool recording = radio_.audioRecorder().recording();
    if (ImGui::Button(recording ? "Stop WAV" : "Record WAV")) {
        if (recording) radio_.audioRecorder().stop();
        else radio_.startAudioRecording();
    }
    ImGui::SameLine();
    if (ImGui::Button("Bookmark")) {
        Bookmark b;
        b.frequencyHz = radio_.vfoHz();
        b.mode = radio_.demod().mode;
        b.bandwidthHz = radio_.demod().bandwidthHz;
        char name[80];
        std::snprintf(name, sizeof(name), "CB Ch %d  %.5f MHz", cbChannel_, b.frequencyHz / 1e6);
        b.name = name;
        b.group = "CB";
        b.favourite = true;
        radio_.bookmarks().add(b);
        radio_.bookmarks().save(bookmarksPath());
    }
    ImGui::SameLine();
    float volume = cfg.volume;
    ImGui::SetNextItemWidth(160);
    if (ImGui::SliderFloat("Volume", &volume, 0.0f, 1.0f, "%.2f")) {
        cfg.volume = volume;
        radio_.setDemod(cfg);
    }

    if (!radio_.hardwareConnected() && radio_.sourceKind() != SourceKind::IqFile) {
        ImGui::TextColored(ImVec4(1, 0.82f, 0.35f, 1), "Connect NESDR SMArt v5 or play an IQ file to listen.");
    }

    const float specH = std::max(180.0f, ImGui::GetContentRegionAvail().y - 8.0f);
    auto hit = spectrumView_.draw(radio_.spectrum(), radio_.vfoHz(), radio_.demod().bandwidthHz, radio_.demod().mode,
                                  view_, specH);
    if (hit.tuned) {
        cbScanning_ = false;
        if (const CbChannel* nearest = cbChannelForFrequency(channels, hit.tunedHz, 6000.0)) {
            tuneCbChannel(nearest->number, true);
        }
    }
    if (hit.panned) radio_.setVfo(hit.tunedHz, true);
    if (hit.wheelSteps != 0.0f) {
        cbScanning_ = false;
        tuneCbChannel(hit.wheelSteps > 0 ? (cbChannel_ >= 40 ? 1 : cbChannel_ + 1)
                                         : (cbChannel_ <= 1 ? 40 : cbChannel_ - 1),
                      true);
    }
    if (hit.bandwidthChanged) {
        cfg.bandwidthHz = hit.bandwidthHz;
        radio_.setDemod(cfg);
    }
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("cb_list_wrap", ImVec2(listW, avail.y), true);
    ImGui::TextUnformatted("CB Channel List");
    ImGui::TextDisabled("%s  ·  channels 1 to 40", cbPlanLabel(plan, region));
    ImGui::BeginChild("cb_rows", ImVec2(0, 0), true);
    for (int i = 0; i < static_cast<int>(channels.size()); ++i) {
        const auto& ch = channels[static_cast<size_t>(i)];
        ImGui::PushID(i);
        char row[160];
        if (!ch.note.empty()) {
            std::snprintf(row, sizeof(row), "Ch %02d   %.5f MHz\n%s", ch.number, ch.frequencyHz / 1e6, ch.note.c_str());
        } else {
            std::snprintf(row, sizeof(row), "Ch %02d   %.5f MHz", ch.number, ch.frequencyHz / 1e6);
        }
        const bool selected = cbChannel_ == ch.number;
        if (ImGui::Selectable(row, selected, 0, ImVec2(0, ch.note.empty() ? 28.0f : 40.0f))) {
            cbScanning_ = false;
            tuneCbChannel(ch.number, true);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

}  // namespace nesdr
