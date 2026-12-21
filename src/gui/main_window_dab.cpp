#include "gui/main_window.hpp"

#include "imgui.h"

#include <GL/gl.h>

#include <algorithm>
#include <cstdio>

extern "C" {
unsigned char* stbi_load_from_memory(const unsigned char* buffer, int len, int* x, int* y, int* channels_in_file,
                                     int desired_channels);
void stbi_image_free(void* retval_from_stbi_load);
}

namespace nesdr {

void MainWindow::uploadMotTexture(const DabStatus& status) {
    if (status.motBytes.size() == motBytesSeen_ && motTexture_ != 0) return;
    motBytesSeen_ = status.motBytes.size();
    if (status.motBytes.empty()) return;
    if (status.motSubtype != 0x01 && status.motSubtype != 0x03) return;
    int w = 0, h = 0, comp = 0;
    unsigned char* pixels = stbi_load_from_memory(status.motBytes.data(), static_cast<int>(status.motBytes.size()), &w,
                                                  &h, &comp, 4);
    if (!pixels || w <= 0 || h <= 0) {
        if (pixels) stbi_image_free(pixels);
        return;
    }
    if (!motTexture_) glGenTextures(1, &motTexture_);
    glBindTexture(GL_TEXTURE_2D, motTexture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    stbi_image_free(pixels);
    motTexW_ = w;
    motTexH_ = h;
}

void MainWindow::drawDabTab() {
    drawDriverNotice();
    const DabStatus st = dab_.status();
    ImGui::TextUnformatted("DAB / DAB+  ·  Band III Mode I  ·  2.048 MS/s");
    if (!radio_.hardwareConnected() && !sdrDriverHeld()) {
        ImGui::TextWrapped("Connect NESDR SMArt v5 to receive DAB / DAB+");
    }
    ImGui::SameLine();
    if (dab_.status().scanning) {
        if (ImGui::Button("Stop scan")) dab_.stopScan();
    } else if (ImGui::Button("Scan DAB Band III")) {
        dab_.startScan();
    }
    if (st.scanning) {
        ImGui::SameLine();
        ImGui::ProgressBar(st.scanProgress, ImVec2(180, 0));
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Band III");
    const auto& blocks = dabBandIII();
    for (size_t i = 0; i < blocks.size(); ++i) {
        if (i && i % 10 != 0) ImGui::SameLine();
        ImGui::PushID(static_cast<int>(i));
        const bool selected = st.block == blocks[i].name;
        if (blocks[i].ukPreferred) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.38f, 0.28f, 1));
        if (selected) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.66f, 1));
        char label[16];
        std::snprintf(label, sizeof(label), "%s", blocks[i].name);
        if (ImGui::Button(label, ImVec2(46, 0))) dab_.tuneBlock(blocks[i].name);
        if (selected) ImGui::PopStyleColor();
        if (blocks[i].ukPreferred) ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%.3f MHz%s", blocks[i].frequencyHz / 1e6,
                              blocks[i].ukPreferred ? "  ·  UK multiplex block" : "");
        }
        ImGui::PopID();
    }
    ImGui::TextDisabled("Green blocks are the UK set: 7D and 8A–12D. 5A 174.928 MHz through 13F 239.200 MHz.");

    ImGui::Columns(3, "dabcols", true);
    ImGui::BeginChild("dab_meters", ImVec2(0, 0), false);
    ImGui::Text("Block %s   %.3f MHz", st.block.c_str(), st.frequencyHz / 1e6);
    ImGui::Text("Signal  %.1f dB", st.signalDb);
    ImGui::ProgressBar(std::clamp((st.snrDb + 5.0f) / 30.0f, 0.0f, 1.0f), ImVec2(-1, 0), "SNR");
    ImGui::Text("SNR  %.1f dB", st.snrDb);
    ImGui::Text("Sync  %s", st.synced ? "locked" : "searching");
    ImGui::Text("Signal present  %s", st.signalPresent ? "yes" : "no");
    const float fib = st.fibTotal > 0 ? 1.0f - static_cast<float>(st.fibErrors) / static_cast<float>(st.fibTotal) : 0.0f;
    ImGui::ProgressBar(std::clamp(fib, 0.0f, 1.0f), ImVec2(-1, 0), "FIB");
    ImGui::Text("FIB errors  %d / %d", st.fibErrors, st.fibTotal);
    ImGui::Text("Frame errors  %d", st.frameErrors);
    ImGui::Text("RS errors  %d", st.rsErrors);
    ImGui::Text("AAC errors  %d", st.aacErrors);
    ImGui::TextWrapped("%s", st.message.c_str());
    ImGui::EndChild();

    ImGui::NextColumn();
    ImGui::BeginChild("dab_services", ImVec2(0, 0), false);
    ImGui::Text("Ensemble  %s", st.ensemble.empty() ? "—" : st.ensemble.c_str());
    ImGui::Text("EID  %s", st.eid.empty() ? "—" : st.eid.c_str());
    const auto mux = civilian_.lookupEnsemble(st.eid);
    if (!mux.area.empty() || !st.ensembleArea.empty()) {
        ImGui::TextWrapped("Area  %s", !st.ensembleArea.empty() ? st.ensembleArea.c_str() : mux.area.c_str());
    } else if (!mux.ensemble.empty()) {
        ImGui::TextWrapped("Ofcom  %s  %s", mux.ensemble.c_str(), mux.block.c_str());
    }
    ImGui::Separator();
    ImGui::TextUnformatted("Services");
    for (int svcIndex = 0; svcIndex < static_cast<int>(st.services.size()); ++svcIndex) {
        const auto& svc = st.services[static_cast<size_t>(svcIndex)];
        ImGui::PushID(svcIndex);
        ImGui::PushID(static_cast<int>(svc.serviceId));
        const bool playing = svc.label == st.serviceLabel;
        char row[160];
        std::snprintf(row, sizeof(row), "%s   %s   %d kbps   subch %d", svc.label.c_str(), svc.codec.c_str(),
                      svc.bitrateKbps, svc.subchannelId);
        if (ImGui::Selectable(row, playing)) dab_.playService(svc.label);
        ImGui::PopID();
        ImGui::PopID();
    }
    if (st.services.empty()) ImGui::TextDisabled("No services yet");
    const auto hits = dab_.scanHits();
    if (!hits.empty()) {
        ImGui::Separator();
        ImGui::Text("Scan hits  %d", static_cast<int>(hits.size()));
        for (int hitIndex = 0; hitIndex < static_cast<int>(hits.size()); ++hitIndex) {
            const auto& hit = hits[static_cast<size_t>(hitIndex)];
            ImGui::PushID(hitIndex);
            ImGui::PushID(hit.block.c_str());
            ImGui::PushID(hit.ensemble.c_str());
            char row[128];
            std::snprintf(row, sizeof(row), "%s  %s  %s", hit.block.c_str(), hit.eid.c_str(), hit.ensemble.c_str());
            if (ImGui::Selectable(row)) dab_.tuneBlock(hit.block);
            ImGui::PopID();
            ImGui::PopID();
            ImGui::PopID();
        }
    }
    ImGui::EndChild();

    ImGui::NextColumn();
    ImGui::BeginChild("dab_now", ImVec2(0, 0), false);
    ImGui::TextUnformatted("Now Playing");
    if (fontUiBold_) ImGui::PushFont(fontUiBold_);
    ImGui::TextWrapped("%s", st.serviceLabel.empty() ? "Select a service" : st.serviceLabel.c_str());
    if (fontUiBold_) ImGui::PopFont();
    if (!st.codec.empty()) {
        ImGui::Text("%s   %d kbps   subchannel %d   %d Hz", st.codec.c_str(), st.bitrateKbps, st.subchannelId,
                    st.audioRate);
    }
    ImGui::Separator();
    ImGui::TextUnformatted("DLS Dynamic Label");
    ImGui::TextWrapped("%s", st.dls.empty() ? "—" : st.dls.c_str());
    ImGui::Separator();
    ImGui::Text("TII  %s", st.tii.empty() ? "—" : st.tii.c_str());
    ImGui::Separator();
    ImGui::TextUnformatted("MOT Slideshow");
    ImGui::TextWrapped("%s", st.motStatus.empty() ? "No MOT object" : st.motStatus.c_str());
    uploadMotTexture(st);
    if (motTexture_ && motTexW_ > 0) {
        const float width = std::min(ImGui::GetContentRegionAvail().x, 280.0f);
        const float height = width * static_cast<float>(motTexH_) / static_cast<float>(motTexW_);
        ImGui::Image(static_cast<ImTextureID>(motTexture_), ImVec2(width, height));
    }
    ImGui::EndChild();
    ImGui::Columns(1);
}

}  // namespace nesdr
