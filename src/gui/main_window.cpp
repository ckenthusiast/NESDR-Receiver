#include "gui/main_window.hpp"

#include "gui/theme.hpp"
#include "scanner/band_presets.hpp"
#include "sdr/device_manager.hpp"
#include "sdr/iq_file_source.hpp"
#include "util/frequency.hpp"
#include "util/paths.hpp"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <GLFW/glfw3.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <GL/gl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace nesdr {

static const double kSteps[] = {10, 100, 500, 1000, 5000, 6250, 8330, 9000, 10000, 12500, 25000, 100000};
static const char* kStepLabels[] = {"10 Hz", "100 Hz", "500 Hz", "1 kHz", "5 kHz", "6.25 kHz",
                                    "8.33 kHz", "9 kHz", "10 kHz", "12.5 kHz", "25 kHz", "100 kHz"};

MainWindow::MainWindow() = default;
MainWindow::~MainWindow() {
    audio_.stop();
    radio_.stop();
    if (window_) {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        glfwDestroyWindow(window_);
        glfwTerminate();
        window_ = nullptr;
    }
}

bool MainWindow::init() {
    if (!glfwInit()) {
        return false;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif
    window_ = glfwCreateWindow(1440, 900, "NESDR Receiver — Nooelec NESDR SMArt v5", nullptr, nullptr);
    if (!window_) {
        glfwTerminate();
        return false;
    }
    glfwMakeContextCurrent(window_);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    applyDarkTheme();
    ImGui_ImplGlfw_InitForOpenGL(window_, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    radio_.start();
    audio_.start(-1, [this](float* out, size_t n) { return radio_.pullAudio(out, n); });
    specCfg_ = radio_.spectrumConfig();
    view_.dbMin = specCfg_.dbMin;
    view_.dbMax = specCfg_.dbMax;
    return true;
}

void MainWindow::run() {
    while (!glfwWindowShouldClose(window_)) {
        glfwPollEvents();
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        frame();
        ImGui::Render();
        int w = 0, h = 0;
        glfwGetFramebufferSize(window_, &w, &h);
        glViewport(0, 0, w, h);
        glClearColor(0.05f, 0.06f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glfwSwapBuffers(window_);
    }
}

double MainWindow::currentStepHz() const {
    return kSteps[std::clamp(stepIndex_, 0, 11)];
}

void MainWindow::applyTuneStep(int direction) {
    radio_.setVfo(radio_.vfoHz() + direction * currentStepHz(), true);
}

void MainWindow::frame() {
    radio_.tickScanner();

    if (!ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) applyTuneStep(1);
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) applyTuneStep(-1);
        if (ImGui::IsKeyPressed(ImGuiKey_Space)) {
            auto cfg = radio_.demod();
            cfg.mute = !cfg.mute;
            radio_.setDemod(cfg);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_A)) radio_.selectVfoA();
        if (ImGui::IsKeyPressed(ImGuiKey_B)) radio_.selectVfoB();
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("NESDR Receiver", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_MenuBar |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

    drawMenu();
    drawToolbar();

    const float sideW = 360.0f;
    const float statusH = 28.0f;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("left", ImVec2(avail.x - sideW - 8.0f, avail.y - statusH), true);
    drawSpectrum();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("right", ImVec2(sideW, avail.y - statusH), true);
    drawSidePanel();
    ImGui::EndChild();
    drawStatus();
    ImGui::End();
}

void MainWindow::drawMenu() {
    if (ImGui::BeginMenuBar()) {
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Quit")) {
                glfwSetWindowShouldClose(window_, 1);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Source")) {
            if (ImGui::MenuItem("Simulated SDR", nullptr, radio_.sourceKind() == SourceKind::Simulated)) {
                sourceIndex_ = 0;
                radio_.setSourceKind(SourceKind::Simulated);
            }
            if (ImGui::MenuItem("RTL-SDR / NESDR", nullptr, radio_.sourceKind() == SourceKind::RtlSdr)) {
                sourceIndex_ = 1;
                radio_.setSourceKind(SourceKind::RtlSdr, rtlIndex_);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Help")) {
            ImGui::TextUnformatted("Click spectrum/waterfall to tune");
            ImGui::TextUnformatted("Wheel: step tune   Ctrl+Wheel: zoom");
            ImGui::TextUnformatted("Right-drag: pan   Arrows: step");
            ImGui::TextUnformatted("Space: mute   A/B: VFO");
            ImGui::EndMenu();
        }
        ImGui::EndMenuBar();
    }
}

void MainWindow::drawToolbar() {
    const auto st = radio_.status();
    ImGui::Text("VFO %s", radio_.usingVfoB() ? "B" : "A");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(180);
    if (ImGui::InputText("##freq", freqBuf_, sizeof(freqBuf_), ImGuiInputTextFlags_EnterReturnsTrue)) {
        const double unit = freqUnit_ == 0 ? 1.0 : freqUnit_ == 1 ? 1e3 : 1e6;
        double hz = 0;
        if (parseFrequency(freqBuf_, unit, hz)) {
            radio_.setVfo(hz, true);
        }
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    ImGui::Combo("##unit", &freqUnit_, "Hz\0kHz\0MHz\0");
    ImGui::SameLine();
    if (ImGui::Button("Tune")) {
        const double unit = freqUnit_ == 0 ? 1.0 : freqUnit_ == 1 ? 1e3 : 1e6;
        double hz = 0;
        if (parseFrequency(freqBuf_, unit, hz)) {
            radio_.setVfo(hz, true);
        }
    }
    ImGui::SameLine();
    if (ImGui::Button(radio_.usingVfoB() ? "VFO B" : "VFO A")) {
        if (radio_.usingVfoB()) radio_.selectVfoA();
        else radio_.selectVfoB();
    }
    ImGui::SameLine();
    if (ImGui::Button("A/B")) radio_.swapVfos();
    ImGui::SameLine();
    ImGui::Text("%s", formatFrequency(st.vfoHz).c_str());
    ImGui::SameLine();
    ImGui::TextDisabled("  %s  %.3f MSPS", demodModeName(st.mode), st.sampleRate / 1e6);

    // Keep the entry box in sync when tuning from the spectrum.
    if (!ImGui::IsAnyItemActive()) {
        const double shown = freqUnit_ == 0 ? st.vfoHz : freqUnit_ == 1 ? st.vfoHz / 1e3 : st.vfoHz / 1e6;
        std::snprintf(freqBuf_, sizeof(freqBuf_), freqUnit_ == 2 ? "%.6f" : "%.3f", shown);
    }
}

void MainWindow::drawSpectrum() {
    ImGui::Text("Spectrum / Waterfall");
    ImGui::SameLine();
    const int fftSizes[] = {1024, 2048, 4096, 8192, 16384};
    const char* fftLabels[] = {"1024", "2048", "4096", "8192", "16384"};
    int fftIdx = 2;
    for (int i = 0; i < 5; ++i) if (fftSizes[i] == specCfg_.fftSize) fftIdx = i;
    ImGui::SetNextItemWidth(90);
    if (ImGui::Combo("##fft", &fftIdx, fftLabels, 5)) {
        specCfg_.fftSize = fftSizes[fftIdx];
        radio_.setSpectrumConfig(specCfg_);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    if (ImGui::SliderFloat("Avg", &specCfg_.averaging, 0.0f, 0.95f, "%.2f")) {
        radio_.setSpectrumConfig(specCfg_);
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("Peak", &specCfg_.peakHold)) {
        view_.peakHold = specCfg_.peakHold;
        radio_.setSpectrumConfig(specCfg_);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    ImGui::DragFloat("Min", &view_.dbMin, 0.5f, -160.0f, -20.0f, "%.0f");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    ImGui::DragFloat("Max", &view_.dbMax, 0.5f, -80.0f, 10.0f, "%.0f");
    ImGui::SameLine();
    int pal = static_cast<int>(view_.palette);
    ImGui::SetNextItemWidth(100);
    if (ImGui::Combo("##pal", &pal, "Classic\0Viridis\0Plasma\0Gray\0")) {
        view_.palette = static_cast<WaterfallPalette>(pal);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset zoom")) {
        view_.zoom = 1.0f;
        view_.pan = 0.0f;
    }

    specCfg_.dbMin = view_.dbMin;
    specCfg_.dbMax = view_.dbMax;
    const auto frame = radio_.spectrum();
    const auto demod = radio_.demod();
    const float h = ImGui::GetContentRegionAvail().y;
    auto hit = spectrumView_.draw(frame, radio_.vfoHz(), demod.bandwidthHz, demod.mode, view_, h);
    if (hit.tuned) {
        radio_.setVfo(hit.tunedHz, true);
    }
    if (hit.wheelSteps != 0.0f) {
        applyTuneStep(hit.wheelSteps > 0 ? 1 : -1);
    }
}

void MainWindow::drawSidePanel() {
    if (ImGui::BeginTabBar("panels")) {
        if (ImGui::BeginTabItem("Tune")) {
            drawTuningTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Demod")) {
            drawDemodTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Hardware")) {
            drawHardwareTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Scanner")) {
            drawScannerTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Record")) {
            drawRecordingTab();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Memory")) {
            drawBookmarksTab();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

void MainWindow::drawTuningTab() {
    ImGui::Text("Source");
    const char* sources[] = {"Simulated SDR", "NESDR / RTL-SDR", "IQ File Replay"};
    if (ImGui::Combo("##src", &sourceIndex_, sources, 3)) {
        if (sourceIndex_ == 0) radio_.setSourceKind(SourceKind::Simulated);
        if (sourceIndex_ == 1) radio_.setSourceKind(SourceKind::RtlSdr, rtlIndex_);
    }
    if (sourceIndex_ == 2) {
        ImGui::InputText("Capture", iqBuf_, sizeof(iqBuf_));
        if (ImGui::Button("Open IQ capture")) {
            radio_.loadIqFile(iqBuf_);
        }
    }

    ImGui::Separator();
    ImGui::SetNextItemWidth(140);
    ImGui::Combo("Step", &stepIndex_, kStepLabels, 12);
    if (ImGui::Button("- Step")) applyTuneStep(-1);
    ImGui::SameLine();
    if (ImGui::Button("+ Step")) applyTuneStep(1);

    ImGui::Separator();
    ImGui::Text("Autotune");
    if (ImGui::Button("Snap strongest in view")) radio_.snapToPeak(true);
    if (ImGui::Button("Snap near VFO")) radio_.snapToPeak(false, 40000.0);
    bool afc = radio_.afc();
    if (ImGui::Checkbox("AFC lock", &afc)) radio_.setAfc(afc);

    ImGui::Separator();
    ImGui::Text("Centre %s", formatFrequency(radio_.centerHz()).c_str());
    ImGui::Text("S-meter %.1f dBFS", radio_.signalDb());
    const float meter = std::clamp((radio_.signalDb() + 120.0f) / 120.0f, 0.0f, 1.0f);
    ImGui::ProgressBar(meter, ImVec2(-1, 0), radio_.squelchOpen() ? "OPEN" : "SQL");
}

void MainWindow::drawDemodTab() {
    auto cfg = radio_.demod();
    int mode = static_cast<int>(cfg.mode);
    if (ImGui::Combo("Mode", &mode, "WFM\0NFM\0AM\0USB\0LSB\0CW\0")) {
        cfg.mode = static_cast<DemodMode>(mode);
        cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        radio_.setDemod(cfg);
    }
    if (cfg.mode == DemodMode::WFM) {
        int de = cfg.deemphasisUs > 60.0f ? 1 : 0;
        if (ImGui::Combo("De-emphasis", &de, "50 us\0 75 us\0")) {
            cfg.deemphasisUs = de == 0 ? 50.0f : 75.0f;
            radio_.setDemod(cfg);
        }
    }
    float bw = cfg.bandwidthHz;
    if (ImGui::SliderFloat("Bandwidth", &bw, 200.0f, 250000.0f, "%.0f Hz", ImGuiSliderFlags_Logarithmic)) {
        cfg.bandwidthHz = bw;
        radio_.setDemod(cfg);
    }
    if (ImGui::SliderFloat("Squelch", &cfg.squelchDb, -100.0f, 0.0f, "%.1f dB")) {
        radio_.setDemod(cfg);
    }
    ImGui::Checkbox("Squelch enable", &cfg.squelchEnabled);
    ImGui::Checkbox("AGC", &cfg.agc);
    ImGui::SliderFloat("Volume", &cfg.volume, 0.0f, 1.0f);
    ImGui::Checkbox("Mute", &cfg.mute);
    radio_.setDemod(cfg);

    ImGui::Separator();
    auto devices = audio_.listPlaybackDevices();
    std::vector<const char*> names;
    names.push_back("Default");
    for (auto& d : devices) names.push_back(d.name.c_str());
    int sel = audioDevice_ + 1;
    if (ImGui::Combo("Audio out", &sel, names.data(), static_cast<int>(names.size()))) {
        audioDevice_ = sel - 1;
        audio_.start(audioDevice_, [this](float* out, size_t n) { return radio_.pullAudio(out, n); });
    }
}

void MainWindow::drawHardwareTab() {
    ImGui::TextWrapped("%s", radio_.devices().rtlStatus().c_str());
    auto devs = radio_.devices().listRtlDevices();
    if (!devs.empty()) {
        std::vector<std::string> labels;
        std::vector<const char*> ptrs;
        for (auto& d : devs) {
            labels.push_back(d.name + "  [" + d.serial + "]");
        }
        for (auto& s : labels) ptrs.push_back(s.c_str());
        if (ImGui::Combo("Device", &rtlIndex_, ptrs.data(), static_cast<int>(ptrs.size()))) {
            if (radio_.sourceKind() == SourceKind::RtlSdr) {
                radio_.setSourceKind(SourceKind::RtlSdr, rtlIndex_);
            }
        }
    } else {
        ImGui::TextDisabled("No RTL-SDR devices detected. Simulated source remains available.");
    }

    const auto& rates = supportedSampleRates();
    int rateIdx = 7;
    for (int i = 0; i < static_cast<int>(rates.size()); ++i) {
        if (std::abs(rates[static_cast<size_t>(i)] - radio_.sampleRate()) < 1.0) rateIdx = i;
    }
    std::vector<std::string> rateLabels;
    std::vector<const char*> ratePtrs;
    for (double r : rates) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.3f MSPS", r / 1e6);
        rateLabels.emplace_back(buf);
    }
    for (auto& s : rateLabels) ratePtrs.push_back(s.c_str());
    if (ImGui::Combo("Sample rate", &rateIdx, ratePtrs.data(), static_cast<int>(ratePtrs.size()))) {
        radio_.setSampleRate(rates[static_cast<size_t>(rateIdx)]);
    }

    bool automatic = radio_.gainAuto();
    if (ImGui::Checkbox("Auto gain", &automatic)) radio_.setGainAuto(automatic);
    bool agc = radio_.rtlAgc();
    if (ImGui::Checkbox("RTL AGC", &agc)) radio_.setRtlAgc(agc);

    auto steps = radio_.gainSteps();
    int gidx = 0;
    float best = 1e9f;
    for (int i = 0; i < static_cast<int>(steps.size()); ++i) {
        const float d = std::abs(steps[static_cast<size_t>(i)] - radio_.gainDb());
        if (d < best) {
            best = d;
            gidx = i;
        }
    }
    if (!steps.empty()) {
        if (ImGui::SliderInt("Gain step", &gidx, 0, static_cast<int>(steps.size()) - 1)) {
            radio_.setGainDb(steps[static_cast<size_t>(gidx)]);
            radio_.setGainAuto(false);
        }
        ImGui::Text("Gain %.1f dB", steps[static_cast<size_t>(gidx)]);
    }

    int ppm = radio_.ppm();
    if (ImGui::SliderInt("PPM correction", &ppm, -50, 50)) {
        radio_.setPpm(ppm);
    }
    ImGui::TextDisabled("SMArt v5 0.5 PPM TCXO default is 0 PPM");

    int ds = static_cast<int>(radio_.directSampling());
    if (ImGui::Combo("Direct sampling", &ds, "Disabled\0I-branch\0Q-branch\0")) {
        radio_.setDirectSampling(static_cast<DirectSampling>(ds));
    }
    ImGui::TextDisabled("HF 100 kHz – 24 MHz uses Q-branch on SMArt v5");

    bool off = radio_.offsetTuning();
    if (ImGui::Checkbox("Offset tuning", &off)) radio_.setOffsetTuning(off);
}

void MainWindow::drawScannerTab() {
    auto& sc = radio_.scanner();
    auto cfg = sc.config();
    static int preset = 0;
    const auto& presets = bandPresets();
    std::vector<const char*> names;
    for (const auto& p : presets) names.push_back(p.name.c_str());
    if (ImGui::Combo("Band", &preset, names.data(), static_cast<int>(names.size()))) {
        const auto& p = presets[static_cast<size_t>(preset)];
        cfg.startHz = p.startHz;
        cfg.endHz = p.endHz;
        cfg.stepHz = p.stepHz;
        cfg.mode = p.mode;
        sc.configure(cfg);
        radio_.setDirectSampling(p.direct);
        auto d = radio_.demod();
        d.mode = p.mode;
        d.bandwidthHz = defaultBandwidth(p.mode);
        radio_.setDemod(d);
        radio_.setVfo(p.startHz, true);
    }

    float startM = static_cast<float>(cfg.startHz / 1e6);
    float endM = static_cast<float>(cfg.endHz / 1e6);
    float stepK = static_cast<float>(cfg.stepHz / 1e3);
    if (ImGui::InputFloat("Start MHz", &startM, 0.1f, 1.0f, "%.4f")) cfg.startHz = startM * 1e6;
    if (ImGui::InputFloat("End MHz", &endM, 0.1f, 1.0f, "%.4f")) cfg.endHz = endM * 1e6;
    if (ImGui::InputFloat("Step kHz", &stepK, 0.5f, 5.0f, "%.3f")) cfg.stepHz = stepK * 1e3;
    ImGui::SliderFloat("SNR threshold", &cfg.snrThresholdDb, 3.0f, 40.0f, "%.1f dB");
    float dwell = static_cast<float>(cfg.dwellSec);
    if (ImGui::SliderFloat("Dwell s", &dwell, 0.05f, 3.0f, "%.2f")) cfg.dwellSec = dwell;
    ImGui::Checkbox("Pause on activity", &cfg.pauseOnActivity);
    sc.configure(cfg);

    if (!sc.running()) {
        if (ImGui::Button("Start scan")) radio_.startScanner();
    } else {
        if (ImGui::Button("Stop scan")) radio_.stopScanner();
        ImGui::SameLine();
        if (sc.state() == ScannerState::Paused && ImGui::Button("Resume")) sc.resume();
    }
    ImGui::SameLine();
    if (ImGui::Button("Lock current")) sc.addLockout(radio_.vfoHz());

    ImGui::Text("State: %s   %.4f MHz",
                sc.state() == ScannerState::Idle ? "idle" :
                sc.state() == ScannerState::Paused ? "paused" : "scanning",
                sc.currentFrequency() / 1e6);

    ImGui::Separator();
    ImGui::Text("Discovered signals");
    if (ImGui::BeginTable("disc", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                          ImVec2(0, 180))) {
        ImGui::TableSetupColumn("MHz");
        ImGui::TableSetupColumn("SNR");
        ImGui::TableSetupColumn("Action");
        ImGui::TableHeadersRow();
        int i = 0;
        for (const auto& d : sc.discovered()) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%.4f", d.frequencyHz / 1e6);
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", d.snrDb);
            ImGui::TableNextColumn();
            ImGui::PushID(i++);
            if (ImGui::SmallButton("Tune")) radio_.setVfo(d.frequencyHz, true);
            ImGui::SameLine();
            if (ImGui::SmallButton("Save")) {
                Bookmark b;
                b.name = formatFrequency(d.frequencyHz);
                b.frequencyHz = d.frequencyHz;
                b.mode = d.mode;
                b.bandwidthHz = defaultBandwidth(d.mode);
                radio_.bookmarks().add(b);
                radio_.bookmarks().save(bookmarksPath());
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void MainWindow::drawRecordingTab() {
    auto& ar = radio_.audioRecorder();
    bool sql = ar.squelchTriggered();
    if (ImGui::Checkbox("Squelch-triggered audio", &sql)) ar.setSquelchTriggered(sql);
    if (!ar.recording()) {
        if (ImGui::Button("Record audio WAV")) ar.start(recordingsDir(), 48000);
    } else {
        if (ImGui::Button("Stop audio")) ar.stop();
        ImGui::Text("Audio %s  %s", formatDuration(ar.durationSec()).c_str(),
                    formatBytes(ar.bytesWritten()).c_str());
    }

    ImGui::Separator();
    const char* fmts[] = {"CF32", "CU8", "WAV"};
    ImGui::Combo("IQ format", &iqFormatIndex_, fmts, 3);
    auto& ir = radio_.iqRecorder();
    if (!ir.recording()) {
        if (ImGui::Button("Record IQ")) {
            IqFormat f = iqFormatIndex_ == 1 ? IqFormat::CU8 : iqFormatIndex_ == 2 ? IqFormat::WAV : IqFormat::CF32;
            ir.start(recordingsDir(), f, radio_.centerHz(), radio_.sampleRate());
        }
    } else {
        if (ImGui::Button("Stop IQ")) ir.stop();
        ImGui::Text("IQ %s  %s", formatDuration(ir.durationSec()).c_str(),
                    formatBytes(ir.bytesWritten()).c_str());
    }

    ImGui::Separator();
    ImGui::Text("Audio recordings");
    auto wavs = listAudioRecordings(recordingsDir());
    if (ImGui::BeginTable("wavs", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                          ImVec2(0, 120))) {
        ImGui::TableSetupColumn("File");
        ImGui::TableSetupColumn("Len");
        ImGui::TableSetupColumn("Play");
        ImGui::TableHeadersRow();
        int i = 0;
        for (const auto& w : wavs) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(w.name.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%s", formatDuration(w.durationSec).c_str());
            ImGui::TableNextColumn();
            ImGui::PushID(i++);
            if (ImGui::SmallButton("Play")) {
                radio_.audioPlayer().load(w.path);
                radio_.audioPlayer().play();
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    auto& player = radio_.audioPlayer();
    if (player.loaded()) {
        if (player.playing()) {
            if (ImGui::Button("Pause")) player.pause();
        } else if (ImGui::Button("Play")) {
            player.play();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop##ap")) player.stop();
        playerSeek_ = static_cast<float>(player.progress());
        if (ImGui::SliderFloat("Seek", &playerSeek_, 0.0f, 1.0f)) {
            player.seekFraction(playerSeek_);
        }
        float vol = player.volume();
        if (ImGui::SliderFloat("Player volume", &vol, 0.0f, 1.0f)) player.setVolume(vol);
        ImGui::Text("%s / %s", formatDuration(player.positionSec()).c_str(),
                    formatDuration(player.durationSec()).c_str());
    }

    ImGui::Separator();
    ImGui::Text("IQ captures");
    auto iqs = listIqRecordings(recordingsDir());
    int j = 0;
    for (const auto& f : iqs) {
        ImGui::PushID(1000 + j++);
        ImGui::TextUnformatted(f.name.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Open")) {
            radio_.loadIqFile(f.path);
            sourceIndex_ = 2;
        }
        ImGui::PopID();
    }
    if (auto* iq = radio_.iqSource(); iq && radio_.sourceKind() == SourceKind::IqFile && iq->isOpen()) {
        if (iq->playing()) {
            if (ImGui::Button("Pause IQ")) iq->pause();
        } else if (ImGui::Button("Play IQ")) {
            iq->play();
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop IQ##p")) iq->stop();
        bool loop = iq->loop();
        if (ImGui::Checkbox("Loop", &loop)) iq->setLoop(loop);
        iqSeek_ = static_cast<float>(iq->progress());
        if (ImGui::SliderFloat("IQ seek", &iqSeek_, 0.0f, 1.0f)) iq->seekFraction(iqSeek_);
    }
}

void MainWindow::drawBookmarksTab() {
    static char query[64] = {};
    static char tag[32] = {};
    ImGui::InputText("Search", query, sizeof(query));
    ImGui::InputText("Tag", tag, sizeof(tag));
    if (ImGui::Button("Add current")) {
        Bookmark b;
        b.name = formatFrequency(radio_.vfoHz());
        b.frequencyHz = radio_.vfoHz();
        b.mode = radio_.demod().mode;
        b.bandwidthHz = radio_.demod().bandwidthHz;
        b.gainDb = radio_.gainDb();
        radio_.bookmarks().add(b);
        radio_.bookmarks().save(bookmarksPath());
    }
    ImGui::SameLine();
    if (ImGui::Button("Export JSON")) radio_.bookmarks().exportJson(configDir() / "bookmarks_export.json");
    ImGui::SameLine();
    if (ImGui::Button("Export CSV")) radio_.bookmarks().exportCsv(configDir() / "bookmarks_export.csv");
    if (ImGui::Button("Import JSON")) radio_.bookmarks().importJson(configDir() / "bookmarks_export.json");
    ImGui::SameLine();
    if (ImGui::Button("Import CSV")) radio_.bookmarks().importCsv(configDir() / "bookmarks_export.csv");

    auto rows = radio_.bookmarks().search(query, tag);
    if (ImGui::BeginTable("bm", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                          ImVec2(0, 220))) {
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("MHz");
        ImGui::TableSetupColumn("Mode");
        ImGui::TableSetupColumn("##a");
        ImGui::TableHeadersRow();
        for (auto& b : rows) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(b.name.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%.4f", b.frequencyHz / 1e6);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(demodModeName(b.mode));
            ImGui::TableNextColumn();
            ImGui::PushID(b.id.c_str());
            if (ImGui::SmallButton("Tune")) {
                radio_.setVfo(b.frequencyHz, true);
                auto cfg = radio_.demod();
                cfg.mode = b.mode;
                cfg.bandwidthHz = b.bandwidthHz;
                radio_.setDemod(cfg);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Edit")) {
                editBookmark_ = b;
                editingBookmark_ = true;
                std::snprintf(editName_, sizeof(editName_), "%s", b.name.c_str());
                std::snprintf(editNotes_, sizeof(editNotes_), "%s", b.notes.c_str());
                std::string tagJoin;
                for (size_t i = 0; i < b.tags.size(); ++i) {
                    if (i) tagJoin += ",";
                    tagJoin += b.tags[i];
                }
                std::snprintf(editTags_, sizeof(editTags_), "%s", tagJoin.c_str());
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Del")) {
                radio_.bookmarks().remove(b.id);
                radio_.bookmarks().save(bookmarksPath());
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    if (editingBookmark_) {
        ImGui::Separator();
        ImGui::InputText("Name", editName_, sizeof(editName_));
        double mhz = editBookmark_.frequencyHz / 1e6;
        if (ImGui::InputDouble("MHz", &mhz, 0.001, 0.1, "%.6f")) editBookmark_.frequencyHz = mhz * 1e6;
        ImGui::InputText("Notes", editNotes_, sizeof(editNotes_));
        ImGui::InputText("Tags", editTags_, sizeof(editTags_));
        if (ImGui::Button("Save edit")) {
            editBookmark_.name = editName_;
            editBookmark_.notes = editNotes_;
            editBookmark_.tags.clear();
            std::string t = editTags_;
            size_t start = 0;
            while (start < t.size()) {
                auto comma = t.find(',', start);
                auto part = t.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
                if (!part.empty()) editBookmark_.tags.push_back(part);
                if (comma == std::string::npos) break;
                start = comma + 1;
            }
            radio_.bookmarks().update(editBookmark_);
            radio_.bookmarks().save(bookmarksPath());
            editingBookmark_ = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) editingBookmark_ = false;
    }
}

void MainWindow::drawStatus() {
    const auto st = radio_.status();
    ImGui::Separator();
    ImGui::Text("%s | %s | centre %s | %s | %.1f dBFS | %s",
                st.running ? "RUN" : "STOP",
                st.sourceName.c_str(),
                formatFrequency(st.centerHz).c_str(),
                demodModeName(st.mode),
                st.signalDb,
                radio_.lastError().empty() ? "OK" : radio_.lastError().c_str());
}

}  // namespace nesdr
