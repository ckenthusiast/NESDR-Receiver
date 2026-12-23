#include "gui/main_window.hpp"

#include "freqdb/freq_db.hpp"
#include "radio/ham_bands.hpp"
#include "util/paths.hpp"

#include "imgui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <string>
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

struct HamRow {
    std::string name;
    std::string detail;
    double hz = 0.0;
    DemodMode mode = DemodMode::USB;
    float bandwidthHz = 2700.0f;
    bool range = false;
};

}  // namespace

void MainWindow::tuneHamFrequency(double hz, DemodMode mode, float bandwidthHz) {
    auto cfg = radio_.demod();
    cfg.mode = mode;
    cfg.bandwidthHz = bandwidthHz > 0.0f ? bandwidthHz : defaultBandwidth(mode);
    cfg.squelchEnabled = mode == DemodMode::NFM;
    radio_.setDemod(cfg);
    radio_.setDirectSampling(hz < 24.0e6 ? DirectSampling::QBranch : DirectSampling::Disabled);
    radio_.setVfo(hz, true);
    hamHz_ = hz;
    const auto bands = hamBandsFor(radio_.region());
    for (int i = 0; i < static_cast<int>(bands.size()); ++i) {
        if (hz + 1.0 >= bands[static_cast<size_t>(i)].startHz && hz - 1.0 <= bands[static_cast<size_t>(i)].endHz) {
            hamBand_ = i;
            break;
        }
    }
}

void MainWindow::drawHamWorkspace() {
    drawDriverNotice();
    const auto bands = hamBandsFor(radio_.region());
    if (hamBand_ < 0 || hamBand_ >= static_cast<int>(bands.size())) hamBand_ = 0;

    const float listW = 380.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("ham_stage", ImVec2(std::max(360.0f, avail.x - listW - 8.0f), avail.y), true);
    ImGui::TextDisabled("Amateur radio  ·  receive only  ·  %s", regionName(radio_.region()));

    for (int i = 0; i < static_cast<int>(bands.size()); ++i) {
        if (i && i % 8 != 0) ImGui::SameLine();
        ImGui::PushID(i);
        const bool on = hamBand_ == i;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.34f, 0.44f, 1));
        if (ImGui::SmallButton(bands[static_cast<size_t>(i)].name.c_str())) {
            hamBand_ = i;
            const HamBand& band = bands[static_cast<size_t>(i)];
            tuneHamFrequency(band.defaultHz, band.mode, band.bandwidthHz);
        }
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
    }

    auto cfg = radio_.demod();
    const char* modes[] = {"LSB", "USB", "CW", "AM", "NFM"};
    int modeIdx = 1;
    if (cfg.mode == DemodMode::LSB) modeIdx = 0;
    else if (cfg.mode == DemodMode::USB) modeIdx = 1;
    else if (cfg.mode == DemodMode::CW) modeIdx = 2;
    else if (cfg.mode == DemodMode::AM) modeIdx = 3;
    else if (cfg.mode == DemodMode::NFM) modeIdx = 4;
    ImGui::SetNextItemWidth(90);
    if (ImGui::Combo("Mode", &modeIdx, modes, 5)) {
        cfg.mode = modeIdx == 0   ? DemodMode::LSB
                   : modeIdx == 1 ? DemodMode::USB
                   : modeIdx == 2 ? DemodMode::CW
                   : modeIdx == 3 ? DemodMode::AM
                                  : DemodMode::NFM;
        cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("10 Hz", hamStepHz_ == 10)) hamStepHz_ = 10;
    ImGui::SameLine();
    if (ImGui::RadioButton("100 Hz", hamStepHz_ == 100)) hamStepHz_ = 100;
    ImGui::SameLine();
    if (ImGui::RadioButton("1 kHz", hamStepHz_ == 1000)) hamStepHz_ = 1000;
    ImGui::SameLine();
    if (ImGui::Button("Fine -")) radio_.setVfo(radio_.vfoHz() - hamStepHz_, true);
    ImGui::SameLine();
    if (ImGui::Button("Fine +")) radio_.setVfo(radio_.vfoHz() + hamStepHz_, true);

    if (fontVfo_) ImGui::PushFont(fontVfo_);
    if (radio_.vfoHz() < 30.0e6) ImGui::Text("%.4f", radio_.vfoHz() / 1e6);
    else ImGui::Text("%.4f", radio_.vfoHz() / 1e6);
    if (fontVfo_) ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextUnformatted("MHz");
    if (radio_.vfoHz() > 0.0) hamHz_ = radio_.vfoHz();

    ImGui::SetNextItemWidth(220);
    if (ImGui::SliderFloat("##ham_bw", &cfg.bandwidthHz, 200.0f, 15000.0f, "")) radio_.setDemod(cfg);
    ImGui::SameLine();
    ImGui::Text("Bandwidth  %.0f Hz", cfg.bandwidthHz);
    bool squelch = cfg.squelchEnabled;
    if (ImGui::Checkbox("Squelch", &squelch)) {
        cfg.squelchEnabled = squelch;
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(180);
    if (ImGui::SliderFloat("##ham_sql", &cfg.squelchDb, -90.0f, -20.0f, "")) radio_.setDemod(cfg);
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
    if (ImGui::SliderFloat("##ham_agc", &cfg.agcSpeed, 0.0f, 1.0f, "")) radio_.setDemod(cfg);
    ImGui::SameLine();
    ImGui::Text("AGC speed  %.2f", cfg.agcSpeed);

    drawSmeter(radio_.signalDb(), radio_.squelchOpen());
    ImGui::TextDisabled("%s", radio_.directSampling() == DirectSampling::QBranch
                                  ? "HF path: Q-branch direct sampling"
                                  : "VHF/UHF path: R820T2/R860 tuner");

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
        char name[64];
        std::snprintf(name, sizeof(name), "HAM %.4f MHz", b.frequencyHz / 1e6);
        b.name = name;
        b.group = "Amateur";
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
        ImGui::TextColored(ImVec4(1, 0.82f, 0.35f, 1), "Connect NESDR SMArt v5 to listen.");
    }

    const float decoderH = 118.0f;
    const float specH = std::max(180.0f, ImGui::GetContentRegionAvail().y - decoderH - 8.0f);
    auto hit = spectrumView_.draw(radio_.spectrum(), radio_.vfoHz(), radio_.demod().bandwidthHz, radio_.demod().mode,
                                  view_, specH);
    if (hit.tuned) tuneHamFrequency(hit.tunedHz, radio_.demod().mode, radio_.demod().bandwidthHz);
    if (hit.panned) radio_.setVfo(hit.tunedHz, true);
    if (hit.wheelSteps != 0.0f) radio_.setVfo(radio_.vfoHz() + (hit.wheelSteps > 0 ? hamStepHz_ : -hamStepHz_), true);
    if (hit.bandwidthChanged) {
        cfg.bandwidthHz = hit.bandwidthHz;
        radio_.setDemod(cfg);
    }

    ImGui::TextUnformatted("Decoders  CW  ·  RTTY  ·  APRS  ·  FT8");
    auto toggles = radio_.decoderToggles();
    if (ImGui::Checkbox("CW", &toggles.cw)) radio_.setDecoderToggles(toggles);
    ImGui::SameLine();
    if (ImGui::Checkbox("RTTY", &toggles.rtty)) radio_.setDecoderToggles(toggles);
    ImGui::SameLine();
    if (ImGui::Checkbox("APRS", &toggles.aprs)) radio_.setDecoderToggles(toggles);
    ImGui::SameLine();
    if (ImGui::Checkbox("FT8", &toggles.ft8)) radio_.setDecoderToggles(toggles);
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) radio_.clearDecodedMessages();
    ImGui::BeginChild("ham_decoder_msgs", ImVec2(0, 78), true);
    const auto messages = radio_.decodedMessages();
    bool any = false;
    for (const auto& msg : messages) {
        if (msg.protocol != "CW" && msg.protocol != "RTTY" && msg.protocol != "APRS" && msg.protocol != "FT8") continue;
        any = true;
        ImGui::Text("%s  %.4f  %s", msg.protocol.c_str(), msg.frequencyHz / 1e6, msg.text.c_str());
    }
    if (!any) ImGui::TextDisabled("Waiting for CW, RTTY, APRS or FT8.");
    ImGui::EndChild();
    ImGui::EndChild();

    ImGui::SameLine();
    ImGui::BeginChild("ham_list_wrap", ImVec2(listW, avail.y), true);
    if (ImGui::RadioButton("Band plan", hamListTab_ == 0)) hamListTab_ = 0;
    ImGui::SameLine();
    if (ImGui::RadioButton("Bookmarks", hamListTab_ == 1)) hamListTab_ = 1;
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##ham_search", "Search amateur frequencies", hamQuery_, sizeof(hamQuery_));

    ImGui::BeginChild("ham_rows", ImVec2(0, 0), true);
    if (hamListTab_ == 1) {
        const auto bookmarks = radio_.bookmarks().search(hamQuery_);
        for (int i = 0; i < static_cast<int>(bookmarks.size()); ++i) {
            const auto& bookmark = bookmarks[static_cast<size_t>(i)];
            const bool hamGroup = bookmark.group == "Amateur" || bookmark.group == "HAM" ||
                                  isHamFrequency(bookmark.frequencyHz, radio_.region());
            if (!hamGroup) continue;
            ImGui::PushID(i);
            ImGui::PushID(bookmark.id.c_str());
            char row[192];
            std::snprintf(row, sizeof(row), "%s\n%.4f MHz  %s", bookmark.name.c_str(), bookmark.frequencyHz / 1e6,
                          demodModeName(bookmark.mode));
            if (ImGui::Selectable(row, std::fabs(radio_.vfoHz() - bookmark.frequencyHz) < 200.0, 0, ImVec2(0, 36))) {
                tuneHamFrequency(bookmark.frequencyHz, bookmark.mode, bookmark.bandwidthHz);
            }
            ImGui::PopID();
            ImGui::PopID();
        }
    } else {
        std::vector<HamRow> rows;
        auto consider = [&](const FreqEntry& entry) {
            if (entry.category != "Amateur") return;
            if (!FrequencyDatabase::regionVisible(entry.region, radio_.region()) && entry.layer != FreqLayer::User) return;
            HamRow row;
            row.name = entry.label;
            row.range = entry.range;
            row.hz = entry.range ? 0.5 * (entry.startHz + entry.endHz) : entry.frequencyHz;
            if (entry.range) {
                if (const HamBand* band = hamBandForFrequency(row.hz, radio_.region())) row.hz = band->defaultHz;
                char detail[96];
                std::snprintf(detail, sizeof(detail), "%.3f - %.3f MHz  %s", entry.startHz / 1e6, entry.endHz / 1e6,
                              entry.recommendedMode.empty() ? "band" : entry.recommendedMode.c_str());
                row.detail = detail;
            } else {
                char detail[96];
                std::snprintf(detail, sizeof(detail), "%.4f MHz  %s", entry.frequencyHz / 1e6,
                              entry.recommendedMode.empty() ? "spot" : entry.recommendedMode.c_str());
                row.detail = detail;
            }
            row.mode = entry.recommendedMode.empty() ? defaultHamMode(row.hz, radio_.region())
                                                     : demodModeFromName(entry.recommendedMode);
            row.bandwidthHz = entry.recommendedBandwidthHz > 0.0f ? entry.recommendedBandwidthHz
                                                                  : defaultBandwidth(row.mode);
            const std::string hay = row.name + " " + row.detail + " " + entry.description;
            if (!matchesQuery(hay, hamQuery_)) return;
            rows.push_back(std::move(row));
        };
        for (const auto& entry : radio_.freqDb().allocations()) consider(entry);
        for (const auto& entry : radio_.freqDb().spots()) consider(entry);
        std::sort(rows.begin(), rows.end(), [](const HamRow& a, const HamRow& b) { return a.hz < b.hz; });
        for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
            const auto& row = rows[static_cast<size_t>(i)];
            ImGui::PushID(i);
            char label[220];
            std::snprintf(label, sizeof(label), "%s\n%s", row.name.c_str(), row.detail.c_str());
            if (ImGui::Selectable(label, std::fabs(radio_.vfoHz() - row.hz) < 250.0, 0, ImVec2(0, 36))) {
                tuneHamFrequency(row.hz, row.mode, row.bandwidthHz);
            }
            ImGui::PopID();
        }
        if (rows.empty()) ImGui::TextDisabled("No amateur entries match this search.");
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

}  // namespace nesdr
