#include "gui/main_window.hpp"
#include "tv/rtl2832u_usb_dvbt.hpp"
#include "tv/win_bda_tuner.hpp"

#include "imgui.h"

#include <GL/gl.h>

#include <algorithm>
#include <cstdio>

namespace nesdr {

bool MainWindow::sharedMuted() const {
    return radio_.demod().mute;
}

void MainWindow::setSharedMute(bool muted) {
    auto cfg = radio_.demod();
    cfg.mute = muted;
    radio_.setDemod(cfg);
    dvbt_.setVolume(cfg.volume, cfg.mute);
    analog_.setVolume(cfg.volume, cfg.mute);
}

size_t MainWindow::pullOutputAudio(float* out, size_t n) {
    const auto cfg = radio_.demod();
    if (radio_.audioPlayer().playing()) {
        const size_t got = radio_.pullAudio(out, n);
        if (cfg.mute && got > 0) std::fill(out, out + got, 0.0f);
        return got;
    }
    size_t got = 0;
    bool external = false;
    if (tvMode_ == 0 && dvbt_.status().playing) {
        got = dvbt_.pullAudio(out, n);
        external = true;
    } else if (tvMode_ == 1 && analog_.active() && analog_.controls().sound != TvSoundCarrier::Off) {
        got = analog_.pullAudio(out, n);
        external = true;
    } else if (dab_.active()) {
        got = dab_.pullAudio(out, n);
        if (got > 0) {
            const float gain = cfg.mute ? 0.0f : cfg.volume;
            for (size_t i = 0; i < got; ++i) out[i] *= gain;
        }
        external = true;
    } else {
        got = radio_.pullAudio(out, n);
    }
    if (cfg.mute && got > 0) std::fill(out, out + got, 0.0f);
    if (external && got > 0 && radio_.audioRecorder().recording()) {
        radio_.audioRecorder().push(out, got, true);
    }
    return got;
}

void MainWindow::uploadTvTexture(const std::vector<uint8_t>& rgb, int width, int height, unsigned& texture, int& texW,
                                 int& texH) {
    if (width <= 0 || height <= 0) return;
    const size_t need = static_cast<size_t>(width) * static_cast<size_t>(height) * 3u;
    if (rgb.size() != need) return;
    if (!texture) glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    if (texW != width || texH != height) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
        texW = width;
        texH = height;
    } else {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    }
}

void MainWindow::enterTvTab() {
    if (explorerOwnsDongle()) return;
    tvSession_ = true;
    if (tvMode_ == 0) enterDvbtMode();
    else enterAnalogMode();
}

void MainWindow::leaveTvTab() {
    pendingTvChannel_.clear();
    leaveDvbtMode();
    analog_.leave();
    tvSession_ = false;
}

void MainWindow::requestTvChannel(const std::string& channel) {
    if (channel.empty()) return;
    drivers_.refresh();
    const bool switching = drivers_.switching() || dvbtSwitchPending_;
    if (!switching && drivers_.frontendPresent() && dvbt_.play(channel)) {
        pendingTvChannel_.clear();
        return;
    }
    pendingTvChannel_.arm(channel);
}

void MainWindow::retryPendingTvChannel() {
    drivers_.refresh();
    const std::string channel =
        pendingTvChannel_.takeIfReady(drivers_.frontendPresent(), drivers_.switching() || dvbtSwitchPending_);
    if (channel.empty()) return;
    if (!dvbt_.active()) dvbt_.enter();
    if (!dvbt_.play(channel)) pendingTvChannel_.arm(channel);
}

void MainWindow::enterDvbtMode() {
    analog_.leave();
    dab_.leave();
    drivers_.refresh();
#ifndef _WIN32
    if (rtl2832uUsbDevicePresent(true)) {
        // Unified libusb handoff (matches Windows): release librtlsdr so Rtl2832uUsbDvbt
        // can open the same dongle directly without reattaching dvb_usb_rtl28xxu.
        radio_.setHotplugPaused(true);
        radio_.releaseHardware();
    } else {
        const bool hardwarePath = radio_.hardwareConnected() || drivers_.frontendPresent() || drivers_.donglePresent();
        if (hardwarePath && !drivers_.frontendPresent()) {
            requestDvbDriver();
        }
    }
#else
    // Unified WinUSB handoff: release librtlsdr so Rtl2832uUsbDvbt can open the same dongle directly.
    radio_.setHotplugPaused(true);
    radio_.releaseHardware();
#endif
    dvbt_.enter();
    tvTabEntered_ = true;
}

void MainWindow::leaveDvbtMode() {
    dvbt_.leave();
    dvbtSwitchPending_ = false;
#ifndef _WIN32
    if (drivers_.dvbHoldsDongle() || drivers_.dvbtMode() || drivers_.kernelDriverActive()) {
        requestSdrDriver();
    } else {
        radio_.setHotplugPaused(false);
        if (!radio_.running() && radio_.sourceKind() != SourceKind::IqFile) radio_.autoConnect();
    }
#else
    drivers_.refresh();
    radio_.setHotplugPaused(false);
    if (!drivers_.kernelDriverActive() && !radio_.running() && radio_.sourceKind() != SourceKind::IqFile) {
        radio_.autoConnect();
    }
#endif
}

void MainWindow::enterAnalogMode() {
    if (dvbt_.active() || drivers_.frontendPresent() || drivers_.dvbtMode()) leaveDvbtMode();
    analog_.attach(&radio_);
    analog_.enter();
}

void MainWindow::tickTv() {
    drivers_.refresh();
    if (dvbtSwitchPending_ && !drivers_.switching()) {
        dvbtSwitchPending_ = false;
        drivers_.refresh();
        dvbt_.leave();
        dvbt_.enter();
        applyPendingQuickTune();
        retryPendingTvChannel();
    }
    finishSdrSwitch();
    if (workspace_ != Workspace::Tv && !tvSession_) return;
    if (tvMode_ == 1 && analog_.active() && radio_.hardwareConnected() && !radio_.tvCaptureActive() &&
        !sdrDriverHeld()) {
        analog_.leave();
        analog_.enter();
    }
    if (tvMode_ == 0) {
        auto cfg = radio_.demod();
        dvbt_.setVolume(cfg.volume, cfg.mute);
        dvbt_.tick();
        retryPendingTvChannel();
    } else {
        auto cfg = radio_.demod();
        analog_.setVolume(cfg.volume, cfg.mute);
        analog_.tick();
    }
}

void MainWindow::drawTvTab() {
    if (ImGui::Button(tvMode_ == 0 ? "[ DVB-T / Freeview SD ]" : "DVB-T / Freeview SD")) {
        if (tvMode_ != 0) {
            tvMode_ = 0;
            enterDvbtMode();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(tvMode_ == 1 ? "[ Analogue TV (Experimental) ]" : "Analogue TV (Experimental)")) {
        if (tvMode_ != 1) {
            tvMode_ = 1;
            enterAnalogMode();
        }
    }

    ImGui::Separator();
    if (tvMode_ == 0) {
        const DvbtStatus st = dvbt_.status();
        if (!drivers_.frontendPresent()) {
#ifdef _WIN32
            ImGui::TextWrapped("%s", drivers_.donglePresent()
                                         ? "Install the WinUSB driver with Zadig to receive both SDR and Freeview SD TV"
                                         : "Connect NESDR SMArt v5 to receive DVB-T");
#else
            ImGui::TextWrapped("%s", radio_.devices().rtlDeviceCount() > 0 || drivers_.donglePresent()
                                         ? "Switch to the DVB-T driver to receive Freeview SD"
                                         : "Connect NESDR SMArt v5 to receive DVB-T");
#endif
        }
        ImGui::TextWrapped("Driver  %s", drivers_.status().c_str());
        if (drivers_.switching()) ImGui::TextUnformatted("Switching to DVB-T…");
#ifdef _WIN32
        if (!drivers_.switching() && !drivers_.frontendPresent()) {
            if (ImGui::Button("Launch Zadig (Install WinUSB Driver)")) requestSdrDriver();
        }
#else
        if (!drivers_.frontendPresent() && (radio_.devices().rtlDeviceCount() > 0 || drivers_.donglePresent())) {
            if (!drivers_.switching() && ImGui::Button("Switch to DVB-T")) requestDvbDriver();
        }
#endif

        if (st.scanning) {
            if (ImGui::Button("Stop scan")) dvbt_.stopScan();
        } else {
            if (ImGui::Button("Scan UK Freeview SD (Ch 21–60)")) {
#ifdef _WIN32
                radio_.setHotplugPaused(true);
                radio_.releaseHardware();
#endif
                dvbt_.startScan(false);
            }
            ImGui::SameLine();
            if (ImGui::Button("Scan VHF + UHF")) {
#ifdef _WIN32
                radio_.setHotplugPaused(true);
                radio_.releaseHardware();
#endif
                dvbt_.startScan(true);
            }
        }
        if (st.scanning || st.scanProgress > 0.0f) {
            ImGui::ProgressBar(st.scanProgress, ImVec2(-1, 0));
            if (!st.scanLine.empty()) ImGui::TextWrapped("%s", st.scanLine.c_str());
        }

        ImGui::Columns(3, "tvcols", false);
        ImGui::BeginChild("tv_meters", ImVec2(0, 0), false);
        ImGui::Text("Channel  %d", st.channel);
        ImGui::Text("Frequency  %.3f MHz", st.frequencyHz / 1e6);
        ImGui::Text("Lock  %s", st.locked ? "yes" : "no");
        ImGui::Text("Signal  %s  Carrier  %s", st.hasSignal ? "yes" : "no", st.hasCarrier ? "yes" : "no");
        ImGui::Text("Viterbi  %s  Sync  %s", st.hasViterbi ? "yes" : "no", st.hasSync ? "yes" : "no");
        ImGui::ProgressBar(std::clamp(st.snrDb / 30.0f, 0.0f, 1.0f), ImVec2(-1, 0), "SNR");
        ImGui::Text("SNR  %.1f dB", st.snrDb);
        ImGui::Text("Signal  %.1f dB", st.signalDb);
        ImGui::Text("BER  %u", st.ber);
        ImGui::Text("Uncorrected  %u", st.uncorrected);
        ImGui::TextWrapped("%s", st.message.c_str());
        ImGui::EndChild();

        ImGui::NextColumn();
        ImGui::BeginChild("tv_channels", ImVec2(0, 0), false);
        ImGui::TextUnformatted("Freeview SD channels");
        const auto services = dvbt_.services();
        for (int svcIndex = 0; svcIndex < static_cast<int>(services.size()); ++svcIndex) {
            const auto& svc = services[static_cast<size_t>(svcIndex)];
            ImGui::PushID(svcIndex);
            ImGui::PushID(static_cast<int>(svc.serviceId));
            char row[160];
            std::snprintf(row, sizeof(row), "%s   Ch %d   %s", svc.name.c_str(), svc.channel, svc.multiplex.c_str());
            if (ImGui::Selectable(row, svc.name == st.playingName)) {
                pendingTvChannel_.clear();
                requestTvChannel(svc.name);
            }
            ImGui::PopID();
            ImGui::PopID();
        }
        if (services.empty()) ImGui::TextDisabled("Scan to list multiplex services");
        ImGui::EndChild();

        ImGui::NextColumn();
        ImGui::BeginChild("tv_video", ImVec2(0, 0), false);
        ImGui::Text("Now playing  %s", st.playingName.empty() ? "—" : st.playingName.c_str());
#ifdef _WIN32
        if (!winFindExecutable("ffplay.exe").empty() && ImGui::Button("Pop Out (ffplay)")) dvbt_.popOut();
#else
        if (ImGui::Button("Pop Out (ffplay)")) dvbt_.popOut();
#endif
        std::vector<uint8_t> rgb;
        int w = 0, h = 0;
        if (dvbt_.copyFrame(rgb, w, h)) uploadTvTexture(rgb, w, h, tvTexture_, tvTexW_, tvTexH_);
#ifdef __linux__
        else tvTexW_ = 0;  // no frame for the current channel: do not keep showing the previous picture
#endif
        if (tvTexture_ && tvTexW_ > 0) {
            const float width = std::min(ImGui::GetContentRegionAvail().x, 640.0f);
            const float height = width * static_cast<float>(tvTexH_) / static_cast<float>(tvTexW_);
            ImGui::Image(static_cast<ImTextureID>(tvTexture_), ImVec2(width, height));
        } else {
            ImGui::TextDisabled("Select a channel to open the video viewport");
        }
        ImGui::EndChild();
        ImGui::Columns(1);
        return;
    }

    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.72f, 0.35f, 1.0f));
    ImGui::TextUnformatted("EXPERIMENTAL ANALOGUE TV");
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", radio_.hardwareConnected() ? "Live SDR envelope" : "Connect NESDR SMArt v5 (SDR mode) for Analogue TV");
    ImGui::TextWrapped("%s", analog_.message().c_str());

    auto controls = analog_.controls();
    int standard = controls.standard == AnalogStandard::Ntsc ? 1 : 0;
    if (ImGui::RadioButton("PAL", standard == 0)) {
        controls.standard = AnalogStandard::Pal;
        analog_.setControls(controls);
    }
    ImGui::SameLine();
    if (ImGui::RadioButton("NTSC", standard == 1)) {
        controls.standard = AnalogStandard::Ntsc;
        analog_.setControls(controls);
    }
    ImGui::SliderFloat("H-Hold", &controls.hHold, 0.98f, 1.02f, "%.4f");
    ImGui::SliderFloat("V-Hold", &controls.vHold, 0.98f, 1.02f, "%.4f");
    ImGui::SliderFloat("Contrast", &controls.contrast, 0.2f, 2.5f, "%.2f");
    ImGui::SliderFloat("Brightness", &controls.brightness, -0.4f, 0.4f, "%.2f");
    ImGui::Checkbox("Invert Video", &controls.invert);
    ImGui::SameLine();
    ImGui::Checkbox("Auto-Gain", &controls.autoGain);
    const char* sounds[] = {"Off", "FM Sound +6.0 MHz UK", "+5.5 MHz EU", "+4.5 MHz US"};
    int sound = static_cast<int>(controls.sound);
    if (ImGui::Combo("TV Sound Carrier", &sound, sounds, 4)) {
        controls.sound = static_cast<TvSoundCarrier>(sound);
    }
    analog_.setControls(controls);

    ImGui::Text("Vision  %.3f MHz   Sync  %s   score %.2f", analog_.visionHz() / 1e6,
                analog_.locked() ? "locked" : "searching", analog_.syncScore());
    if (analog_.scanning()) {
        if (ImGui::Button("Stop analogue scan")) analog_.stopScan();
        ImGui::ProgressBar(analog_.scanProgress(), ImVec2(-1, 0));
    } else if (ImGui::Button("Scan Analogue Channels")) {
        analog_.startScan();
    }

    ImGui::BeginChild("analog_presets", ImVec2(280, 220), true);
    const auto& presets = analogTvPresets();
    for (int presetIndex = 0; presetIndex < static_cast<int>(presets.size()); ++presetIndex) {
        const auto& preset = presets[static_cast<size_t>(presetIndex)];
        ImGui::PushID(presetIndex);
        char row[80];
        std::snprintf(row, sizeof(row), "%s  %.2f", preset.name, preset.visionHz / 1e6);
        if (ImGui::Selectable(row, std::fabs(analog_.visionHz() - preset.visionHz) < 1.0)) analog_.tune(preset.visionHz);
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::SameLine();
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    if (analog_.copyFrame(rgb, w, h)) uploadTvTexture(rgb, w, h, analogTexture_, analogTexW_, analogTexH_);
    if (analogTexture_ && analogTexW_ > 0) {
        const float height = 288.0f;
        const float width = height * static_cast<float>(analogTexW_) / static_cast<float>(analogTexH_);
        ImGui::Image(static_cast<ImTextureID>(analogTexture_), ImVec2(width * 1.6f, height * 1.4f));
    } else {
        ImGui::TextDisabled("Waiting for the CRT raster");
    }
}

}  // namespace nesdr
