#include "gui/main_window.hpp"

#include "freqdb/freq_db.hpp"
#include "gui/theme.hpp"
#include "radio/band_plan.hpp"
#include "radio/cb_channels.hpp"
#include "scanner/signal_class.hpp"
#include "record/audio_player.hpp"
#include "sdr/device_manager.hpp"
#include "util/frequency.hpp"
#include "util/paths.hpp"
#include "util/recording_name.hpp"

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
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#ifndef _WIN32
#include <unistd.h>
#endif

namespace nesdr {

MainWindow::MainWindow() {
    dab_.attach(&radio_);
    analog_.attach(&radio_);
}

MainWindow::~MainWindow() {
    persist();
    explorer_.stop();
    explorer_.database().saveAtomic();
    leaveTvTab();
    dab_.leave();
    audio_.stop();
    radio_.stop();
    if (motTexture_) {
        glDeleteTextures(1, &motTexture_);
        motTexture_ = 0;
    }
    if (tvTexture_) {
        glDeleteTextures(1, &tvTexture_);
        tvTexture_ = 0;
    }
    if (analogTexture_) {
        glDeleteTextures(1, &analogTexture_);
        analogTexture_ = 0;
    }
    if (window_) {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        glfwDestroyWindow(window_);
        glfwTerminate();
        window_ = nullptr;
    }
}

std::string MainWindow::fontPath(const char* name) const {
    namespace fs = std::filesystem;
    const fs::path candidates[] = {
        fs::path("fonts") / name,
        fs::path("assets/fonts") / name,
        fs::path("../assets/fonts") / name,
    };
    for (const auto& p : candidates) {
        if (fs::exists(p)) return p.string();
    }
#ifdef _WIN32
    char buf[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    fs::path exe = fs::path(buf).parent_path();
#else
    char buf[4096] = {};
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    fs::path exe = n > 0 ? fs::path(std::string(buf, static_cast<size_t>(n))).parent_path() : fs::current_path();
#endif
    if (fs::exists(exe / "fonts" / name)) return (exe / "fonts" / name).string();
    if (fs::exists(exe / ".." / "assets" / "fonts" / name)) return (exe / ".." / "assets" / "fonts" / name).string();
    return (fs::path("assets/fonts") / name).string();
}

void MainWindow::loadFonts() {
    ImGuiIO& io = ImGui::GetIO();
    const std::string ui = fontPath("Inter-Regular.ttf");
    const std::string bold = fontPath("Inter-SemiBold.ttf");
    const std::string mono = fontPath("JetBrainsMono-Regular.ttf");
    const std::string monoMed = fontPath("JetBrainsMono-Medium.ttf");
    fontUi_ = io.Fonts->AddFontFromFileTTF(ui.c_str(), 16.0f);
    fontUiBold_ = io.Fonts->AddFontFromFileTTF(bold.c_str(), 16.0f);
    fontMono_ = io.Fonts->AddFontFromFileTTF(mono.c_str(), 15.0f);
    fontVfo_ = io.Fonts->AddFontFromFileTTF(monoMed.c_str(), 42.0f);
    if (!fontUi_) io.Fonts->AddFontDefault();
}

bool MainWindow::init() {
    if (!glfwInit()) return false;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
#endif

    session_.recordingsPath = defaultRecordingsDir();
    loadSession(sessionConfigPath(), session_);
    if (session_.recordingsPath.empty()) session_.recordingsPath = defaultRecordingsDir();
    ensureDir(session_.recordingsPath);
    workspace_ = session_.workspace;
    sidebarTab_ = static_cast<int>(workspace_);
    cbChannel_ = session_.cbChannel >= 1 && session_.cbChannel <= 40 ? session_.cbChannel : 19;
    cbPlan_ = session_.cbPlan == "uk81" ? 1 : 0;
    cbMode_ = cbModeAllowed(session_.cbMode) ? session_.cbMode : defaultCbMode(session_.region);
    cbBandwidthHz_ = session_.cbBandwidthHz > 0.0f ? session_.cbBandwidthHz
                                                   : defaultCbBandwidth(cbMode_, session_.region);
    if (workspace_ == Workspace::Cb && cbModeAllowed(session_.mode)) {
        cbMode_ = session_.mode;
        if (session_.bandwidthHz > 0.0f) cbBandwidthHz_ = session_.bandwidthHz;
    }
    sidebarPicked_ = false;
    drawerOpen_ = session_.drawerOpen;
    drawerTab_ = session_.drawerTab;
    drawerHeight_ = session_.drawerHeight;
    sidebarWidth_ = session_.sidebarWidth;
    std::snprintf(recPath_, sizeof(recPath_), "%s", session_.recordingsPath.c_str());
    if (demoV3_ || demoV4_ || demoV5_ || demoV6_) {
        session_.windowW = 1440;
        session_.windowH = 900;
    }

    window_ = glfwCreateWindow(session_.windowW > 800 ? session_.windowW : 1440,
                               session_.windowH > 600 ? session_.windowH : 900,
                               "NESDR SMArt v5 Receiver", nullptr, nullptr);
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
    io.IniFilename = nullptr;
#ifdef NDEBUG
    // Release builds keep the fixed IDs, and hide the programmer conflict overlay from end users.
    io.ConfigDebugHighlightIdConflicts = false;
#endif
    loadFonts();
    applyDarkTheme();
    ImGui_ImplGlfw_InitForOpenGL(window_, true);
    ImGui_ImplOpenGL3_Init("#version 330");

    if (demoV3_ || demoV4_ || demoV5_ || demoV6_) {
        session_.windowW = 1440;
        session_.windowH = 900;
        session_.drawerOpen = true;
        session_.drawerTab = 0;
        session_.sidebarTab = 0;
    }
    civilian_.load();
    radio_.applySettings(session_);
    radio_.setRecordingsPath(session_.recordingsPath);
    quickList_.setPath(configDir() / "quick_list.json");
    if (!quickList_.load()) {
        quickList_.importSavedScans(configDir() / "dab_scan.json", configDir() / "dvbt_channels.json");
    }
    explorer_.database().setPath(configDir() / "rf_explorer_db.json");
    explorer_.database().load();
    std::snprintf(explorerSessionNotes_, sizeof(explorerSessionNotes_), "%s", explorer_.database().sessionNotes().c_str());
    explorerNotesLoaded_ = true;
    syncExplorerCatalog();
    drivers_.refresh();
    const bool startInDvbt = workspace_ == Workspace::Tv && tvMode_ == 0;
    if (startInDvbt) {
        radio_.setHotplugPaused(true);
        radio_.releaseHardware();
    } else if (sdrDriverHeld() || drivers_.switching()) {
        // SDR/DAB startup: if the DVB kernel driver auto-bound the dongle, detach it in-process.
        radio_.setHotplugPaused(true);
        radio_.releaseHardware();
        drivers_.switchToSdr();
        drivers_.waitUntilIdle(2000);
        drivers_.refresh();
        radio_.setHotplugPaused(false);
        radio_.autoConnect();
    } else {
        radio_.autoConnect();
    }
    sourceIndex_ = radio_.sourceKind() == SourceKind::IqFile ? 1 : 0;

    if (radio_.bookmarks().all().empty()) {
        Bookmark a;
        a.name = "SIM FM 1";
        a.frequencyHz = 100.2e6;
        a.mode = DemodMode::WFM;
        a.bandwidthHz = 150000;
        a.group = "FM Broadcast";
        a.favourite = true;
        radio_.bookmarks().add(a);
        Bookmark b;
        b.name = "SIM FM 2";
        b.frequencyHz = 101.1e6;
        b.mode = DemodMode::WFM;
        b.bandwidthHz = 150000;
        b.group = "FM Broadcast";
        b.favourite = true;
        radio_.bookmarks().add(b);
        radio_.bookmarks().save(bookmarksPath());
    }

    audio_.start(-1, [this](float* out, size_t n) { return pullOutputAudio(out, n); });
    if (demoV3_) {
        drawerOpen_ = true;
        drawerTab_ = 0;
        drawerHeight_ = 400.0f;
        sidebarWidth_ = 400.0f;
        workspace_ = Workspace::Fm;
        sidebarTab_ = 0;
        radio_.startDemoAutomation();
        demoStage_ = 1;
    }
    if (demoV4_) {
        drawerOpen_ = true;
        drawerTab_ = 0;
        drawerHeight_ = 246.0f;
        sidebarWidth_ = 470.0f;
        workspace_ = Workspace::RfScanner;
        sidebarTab_ = static_cast<int>(workspace_);
        dbLabelsOn_ = true;
        explainerExpanded_ = false;
        if (const BandPlan* band = findBandPlan("eu-2m")) radio_.applyBand(*band);
        radio_.setVfo(144.800e6, true);
        radio_.seedDemoScanHistory();
        scanView_ = 0;
        demoStage_ = 1;
        demoStarted_ = glfwGetTime();
    }
    if (demoV5_) {
        workspace_ = Workspace::Dab;
        sidebarTab_ = static_cast<int>(workspace_);
        sidebarPicked_ = true;
        drawerOpen_ = false;
        enterDabTab();
        dab_.requestService("12B", 0, "BBC Radio 4");
        demoStage_ = 1;
        demoStarted_ = glfwGetTime();
    }
    if (demoV6_) {
        workspace_ = Workspace::Tv;
        sidebarTab_ = static_cast<int>(workspace_);
        sidebarPicked_ = true;
        drawerOpen_ = false;
        tvMode_ = 0;
        enterTvTab();
        dvbt_.startScan(false);
        demoStage_ = 1;
        demoStarted_ = glfwGetTime();
    } else if (workspace_ == Workspace::Dab) {
        enterDabTab();
        dab_.loadSavedScan();
        if (!session_.dabService.empty()) dab_.requestService(dab_.status().block, 0, session_.dabService);
    } else if (workspace_ == Workspace::Tv) {
        enterTvTab();
        if (!session_.tvChannel.empty()) requestTvChannel(session_.tvChannel);
    } else if (!workspaceIsPassive(workspace_)) {
        if (workspace_ == Workspace::Cb) {
            cbPlan_ = session_.cbPlan == "uk81" && radio_.region() != Region::UsNa ? 1 : 0;
            if (!cbModeAllowed(session_.cbMode)) {
                cbMode_ = defaultCbMode(radio_.region());
                cbBandwidthHz_ = defaultCbBandwidth(cbMode_, radio_.region());
            }
        }
        applyWorkspaceTuning(workspace_);
        radio_.setHamReceive(workspace_ == Workspace::Ham);
    }
    amStepKhz_ = radio_.region() == Region::UsNa ? 10 : 9;
    view_.dbMin = radio_.spectrumConfig().dbMin;
    view_.dbMax = radio_.spectrumConfig().dbMax;
    view_.peakHold = radio_.spectrumConfig().peakHold;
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

void MainWindow::persist() {
    session_ = radio_.captureSettings();
    session_.sidebarTab = static_cast<int>(workspace_);
    session_.workspace = workspace_;
    session_.dabService = dab_.status().serviceLabel;
    session_.tvChannel = dvbt_.status().playingName;
    if (workspace_ == Workspace::Cb) rememberCbDemod();
    session_.cbPlan = cbPlan_ == 1 && radio_.region() != Region::UsNa ? "uk81" : "cept";
    session_.cbChannel = cbChannel_;
    session_.cbMode = cbMode_;
    session_.cbBandwidthHz = cbBandwidthHz_;
    if (session_.tvChannel.empty()) session_.tvChannel = pendingTvChannel_.pending;
    session_.drawerOpen = drawerOpen_;
    session_.drawerTab = drawerTab_;
    session_.drawerHeight = drawerHeight_;
    session_.sidebarWidth = sidebarWidth_;
    session_.recordingsPath = radio_.recordingsPath().string();
    if (window_) {
        glfwGetWindowSize(window_, &session_.windowW, &session_.windowH);
    }
    saveSession(sessionConfigPath(), session_);
    radio_.bookmarks().save(bookmarksPath());
    explorer_.database().setSessionNotes(explorerSessionNotes_);
    explorer_.database().saveAtomic();
}

double MainWindow::stepHz() const {
    if (const BandPlan* b = findBandPlan(radio_.activeBandId())) return b->stepHz;
    return radio_.demod().mode == DemodMode::WFM ? 100000.0 : 12500.0;
}

void MainWindow::applyRegion(Region r) {
    radio_.setRegion(r);
    auto bands = bandPlansFor(r);
    if (!bands.empty()) {
        radio_.applyBand(bands.front());
        bandIndex_ = 0;
    }
    auto cfg = radio_.demod();
    cfg.deemphasisUs = defaultDeemphasisUs(r);
    radio_.setDemod(cfg);
    if (r == Region::UsNa) cbPlan_ = 0;
    if (workspace_ == Workspace::Cb) applyWorkspaceTuning(Workspace::Cb);
}

void MainWindow::tuneBookmark(const Bookmark& b) {
    auto cfg = radio_.demod();
    cfg.mode = b.mode;
    cfg.bandwidthHz = b.bandwidthHz;
    radio_.setDemod(cfg);
    radio_.setVfo(b.frequencyHz, true);
}

void MainWindow::saveBookmark() {
    Bookmark b;
    b.frequencyHz = radio_.vfoHz();
    b.mode = radio_.demod().mode;
    b.bandwidthHz = radio_.demod().bandwidthHz;
    std::string ps = radio_.stationLabel();
    if (!ps.empty()) b.name = ps;
    else {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.4f MHz", b.frequencyHz / 1e6);
        b.name = buf;
    }
    if (const BandPlan* band = findBandPlan(radio_.activeBandId())) b.group = band->name;
    b.favourite = true;
    radio_.bookmarks().add(b);
    radio_.bookmarks().save(bookmarksPath());
}

void MainWindow::finishSdrSwitch() {
    if (!sdrSwitchPending_ || drivers_.switching()) return;
    sdrSwitchPending_ = false;
    drivers_.refresh();
    radio_.setHotplugPaused(watchingDvbt());
    if (explorerStartPending_ && !drivers_.switching()) {
        explorerStartPending_ = false;
        releaseDongleForExplorer();
        if (!explorer_.start()) {
            radio_.setHotplugPaused(false);
            radio_.autoConnect();
        }
        return;
    }
    if (!watchingDvbt() && !explorerOwnsDongle()) radio_.autoConnect();
    sourceIndex_ = radio_.sourceKind() == SourceKind::IqFile ? 1 : 0;
    if (dab_.active() && radio_.hardwareConnected()) {
        dab_.leave(false);
        dab_.enter();
    }
    if (workspace_ == Workspace::Tv && tvMode_ == 1 && radio_.hardwareConnected()) {
        analog_.leave();
        analog_.enter();
    }
    applyPendingQuickTune();
}

void MainWindow::requestSdrDriver() {
    if (drivers_.switching()) return;
    dvbt_.leave();
    analog_.leave();
    radio_.releaseHardware();
    radio_.setHotplugPaused(true);
    sourceIndex_ = 0;
    drivers_.switchToSdr();
    sdrSwitchPending_ = true;
}

void MainWindow::requestDvbDriver() {
    if (drivers_.switching()) return;
    dab_.leave();
    dabTabEntered_ = false;
    analog_.leave();
    radio_.releaseHardware();
    radio_.setHotplugPaused(true);
    sourceIndex_ = 0;
    drivers_.switchToDvb();
    dvbtSwitchPending_ = true;
}

bool MainWindow::watchingDvbt() const {
    if (tvMode_ != 0) return false;
    if (workspace_ == Workspace::Tv) return true;
    return tvSession_ && workspaceIsPassive(workspace_);
}

bool MainWindow::sdrDriverHeld() const {
    if (watchingDvbt()) return dvbt_.active() || drivers_.dvbHoldsDongle() || drivers_.dvbtMode();
    return drivers_.dvbHoldsDongle() || (!radio_.hardwareConnected() && drivers_.kernelDriverActive());
}

void MainWindow::drawDriverNotice() {
    if (workspace_ != Workspace::Fm && workspace_ != Workspace::Am && workspace_ != Workspace::Sw &&
        workspace_ != Workspace::Vhf && workspace_ != Workspace::Uhf && workspace_ != Workspace::Ham &&
        workspace_ != Workspace::Cb && workspace_ != Workspace::Dab && workspace_ != Workspace::RfScanner) {
        return;
    }
    if (!sdrDriverHeld() && !drivers_.switching()) return;
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.82f, 0.35f, 1.0f));
#ifdef _WIN32
    ImGui::TextWrapped("%s", drivers_.switching() ? "Opening Zadig…"
                                                  : "Windows BDA DVB-T driver is currently active — use Zadig to switch to WinUSB for SDR");
    ImGui::PopStyleColor();
    if (!drivers_.switching() && ImGui::Button("Launch Zadig (WinUSB SDR)")) requestSdrDriver();
#else
    ImGui::TextWrapped("%s", drivers_.switching() ? "Switching the NESDR to SDR…"
                                                  : "DVB-T driver is currently active — switching back to SDR");
    ImGui::PopStyleColor();
    if (!drivers_.switching() && ImGui::Button("Switch to SDR")) requestSdrDriver();
#endif
    ImGui::Separator();
}

void MainWindow::tick() {
    tickTv();
    finishSdrSwitch();
    applyExplorerTune();
    logQuickListFinds();
    applyPendingQuickTune();
    drivers_.refresh();
    // RF Explorer keeps the NESDR until the sweep is paused or stopped.
    if (explorerOwnsDongle() || explorerStartPending_) {
        radio_.setHotplugPaused(true);
        if (radio_.hardwareConnected()) radio_.releaseHardware();
        return;
    }
    if (explorer_.running() && explorer_.paused() && !explorerTunePending_ && !radio_.hardwareConnected() &&
        !watchingDvbt()) {
        radio_.setHotplugPaused(false);
        radio_.autoConnect();
    }
    // While the user is watching or scanning DVB-T, leave dvb_usb_rtl28xxu attached.
    if (watchingDvbt() || drivers_.switching() || sdrSwitchPending_ || dvbtSwitchPending_) {
        radio_.setHotplugPaused(true);
        return;
    }
    // A freshly plugged dongle is often claimed by dvb_usb_rtl28xxu on Linux.
    // Detach it in-process so SDR/DAB can open the device. On Windows, show the
    // driver notice instead of auto-launching Zadig.
    if (sdrDriverHeld()) {
#ifndef _WIN32
        requestSdrDriver();
#endif
        return;
    }
    radio_.setHotplugPaused(false);
    // IQ replay is left alone.
    if (demoV3_ || demoV4_ || demoV5_ || demoV6_) return;
    if (radio_.sourceKind() == SourceKind::IqFile) return;

    const auto action = radio_.pollHotplug();
    if (action == RadioEngine::HotplugAction::Connected) {
        sourceIndex_ = 0;
        if (dab_.active()) {
            dab_.leave(false);
            dab_.enter();
        }
    } else if (action == RadioEngine::HotplugAction::Disconnected) {
        sourceIndex_ = 0;
        if (dab_.active()) {
            dab_.leave(false);
            dab_.enter();
        }
    }
}

void MainWindow::frame() {
    tick();
    radio_.tickScanner();
    radio_.tickSeekScan();
    radio_.tickAutomation();
    tickCbScan();
    radio_.freqDb().pollEibiSync();
    civilian_.pollSync();
    dab_.tick();
    tickDemo();

    if (!ImGui::GetIO().WantTextInput) {
        if (ImGui::IsKeyPressed(ImGuiKey_Space)) {
            setSharedMute(!sharedMuted());
        }
        if (ImGui::IsKeyPressed(ImGuiKey_A)) radio_.selectVfoA();
        if (ImGui::IsKeyPressed(ImGuiKey_B)) radio_.selectVfoB();
        const auto favs = radio_.bookmarks().favourites();
        for (int i = 0; i < 9 && i < static_cast<int>(favs.size()); ++i) {
            if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(ImGuiKey_1 + i))) {
                tuneBookmark(favs[static_cast<size_t>(i)]);
            }
        }
    }

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 8));
    ImGui::Begin("NESDR", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

    if (fontUi_) ImGui::PushFont(fontUi_);
    drawRibbon();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    ImGui::BeginChild("workspace", ImVec2(avail.x, std::max(180.0f, avail.y)), false);
    drawWorkspace();
    ImGui::EndChild();
    if (fontUi_) ImGui::PopFont();
    ImGui::End();
    ImGui::PopStyleVar();

    saveAccum_ += ImGui::GetIO().DeltaTime;
    if (saveAccum_ > 2.0) {
        persist();
        saveAccum_ = 0.0;
    }
}

void MainWindow::drawVfo() {
    const double hz = radio_.vfoHz();
    long long v = std::llround(hz);
    if (v < 0) v = 0;
    char digits[24];
    std::snprintf(digits, sizeof(digits), "%010lld", v);

    if (fontVfo_) ImGui::PushFont(fontVfo_);
    ImGui::BeginGroup();
    for (int i = 0; i < 10; ++i) {
        if (i == 4) {
            ImGui::SameLine(0, 2);
            ImGui::TextUnformatted(".");
            ImGui::SameLine(0, 2);
        } else if (i > 0) {
            ImGui::SameLine(0, 1);
        }
        const double decade = std::pow(10.0, 9 - i);
        char id[16];
        std::snprintf(id, sizeof(id), "##d%d", i);
        const ImVec2 p = ImGui::GetCursorScreenPos();
        char label[2] = {digits[i], 0};
        ImGui::InvisibleButton(id, ImVec2(22, 40));
        const bool hover = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(p, ImVec2(p.x + 22, p.y + 40), hover ? IM_COL32(28, 40, 54, 255) : IM_COL32(16, 22, 30, 255), 4);
        dl->AddText(ImVec2(p.x + 3, p.y + 2), IM_COL32(120, 230, 210, 255), label);
        if (hover && ImGui::GetIO().MouseWheel != 0.0f) {
            radio_.setVfo(hz + (ImGui::GetIO().MouseWheel > 0 ? decade : -decade), true);
        }
        if (ImGui::IsItemClicked()) {
            const float mid = p.y + 20.0f;
            radio_.setVfo(hz + (ImGui::GetIO().MousePos.y < mid ? decade : -decade), true);
        }
    }
    ImGui::SameLine();
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 10);
    ImGui::TextUnformatted("MHz");
    ImGui::EndGroup();
    if (fontVfo_) ImGui::PopFont();

    if (ImGui::Button(radio_.usingVfoB() ? "VFO B" : "VFO A")) {
        if (radio_.usingVfoB()) radio_.selectVfoA();
        else radio_.selectVfoB();
    }
    ImGui::SameLine();
    if (ImGui::Button("A/B")) radio_.swapVfos();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    if (ImGui::InputText("##vfotype", vfoEdit_, sizeof(vfoEdit_), ImGuiInputTextFlags_EnterReturnsTrue)) {
        double typed = 0;
        if (parseFrequency(vfoEdit_, 1e6, typed)) radio_.setVfo(typed, true);
        vfoEdit_[0] = 0;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Type MHz and press Enter");
}

void MainWindow::drawSmeter(float signalDb, bool open) {
    // S9 is about -73 dBFS; each S-unit is 6 dB. S1 sits near -121 dBFS.
    const float s9 = -73.0f;
    float s = 1.0f + (signalDb - (s9 - 48.0f)) / 6.0f;
    s = std::clamp(s, 0.0f, 9.0f + 40.0f / 6.0f);
    char text[48];
    if (signalDb <= s9) std::snprintf(text, sizeof(text), "S%.0f  %.0f dBFS", std::max(1.0f, std::floor(s)), signalDb);
    else std::snprintf(text, sizeof(text), "S9+%.0f  %.0f dBFS", signalDb - s9, signalDb);

    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float w = 220.0f;
    const float h = 18.0f;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(18, 24, 32, 255), 3);
    const float frac = std::clamp((signalDb + 121.0f) / (121.0f - 33.0f), 0.0f, 1.0f);
    dl->AddRectFilled(p, ImVec2(p.x + w * frac, p.y + h), IM_COL32(40, 170, 120, 255), 3);
    ImGui::Dummy(ImVec2(w, h));
    ImGui::SameLine();
    ImGui::TextUnformatted(text);
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, open ? ImVec4(0.12f, 0.45f, 0.32f, 1) : ImVec4(0.45f, 0.22f, 0.18f, 1));
    ImGui::Button(open ? "OPEN" : "SQUELCHED", ImVec2(108, 0));
    ImGui::PopStyleColor();
}

void MainWindow::drawCockpit() {
    ImGui::BeginChild("cockpit", ImVec2(0, 196), true);
    drawVfo();
    ImGui::SameLine(0, 24);
    ImGui::BeginGroup();
    if (radio_.demod().mode == DemodMode::WFM) {
        std::string ps = radio_.rdsPs();
        std::string rt = radio_.rdsRadioText();
        if (ps.find_first_not_of(' ') == std::string::npos) ps = radio_.rdsSynced() ? "RDS" : "RDS …";
        if (fontUiBold_) ImGui::PushFont(fontUiBold_);
        ImGui::Text("RDS  %s", ps.c_str());
        if (fontUiBold_) ImGui::PopFont();
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 420);
        ImGui::TextWrapped("%s", rt.c_str());
        ImGui::PopTextWrapPos();
    } else {
        ImGui::TextDisabled("RDS available in WFM");
    }
    ImGui::EndGroup();

    ImGui::Separator();
    const char* modes[] = {"WFM", "NFM", "AM", "USB", "LSB", "CW"};
    auto cfg = radio_.demod();
    int mode = static_cast<int>(cfg.mode);
    ImGui::SetNextItemWidth(90);
    if (ImGui::Combo("Mode", &mode, modes, 6)) {
        cfg.mode = static_cast<DemodMode>(mode);
        cfg.bandwidthHz = defaultBandwidth(cfg.mode);
        radio_.setDemod(cfg);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    if (ImGui::SliderFloat("Vol", &cfg.volume, 0.0f, 1.0f, "%.2f")) radio_.setDemod(cfg);

    ImGui::SameLine();
    ImGui::SetNextItemWidth(140);
    if (ImGui::SliderFloat("SQL", &cfg.squelchDb, -100.0f, -10.0f, "%.0f")) radio_.setDemod(cfg);
    ImGui::SameLine();
    drawSmeter(radio_.signalDb(), radio_.squelchOpen());
    bool cleanOn = radio_.clean().autoClean;
    if (ImGui::Checkbox("Auto Clean", &cleanOn)) {
        auto c = radio_.clean();
        c.autoClean = cleanOn;
        radio_.setClean(c);
    }
    ImGui::SameLine();
    ImGui::TextUnformatted(radio_.cleanStatus().badge.c_str());
    ImGui::EndChild();
}

void MainWindow::drawSpectrum() {
    std::vector<SpectrumFlag> flags;
    const auto& bms = radio_.bookmarks().all();
    for (int i = 0; i < static_cast<int>(bms.size()); ++i) {
        SpectrumFlag f;
        f.frequencyHz = bms[static_cast<size_t>(i)].frequencyHz;
        f.label = bms[static_cast<size_t>(i)].name;
        f.index = i;
        flags.push_back(f);
    }
    ImGui::Checkbox("DB Labels", &dbLabelsOn_);
    ImGui::SameLine();
    ImGui::TextDisabled("Known spots and allocations in view");
    std::vector<SpectrumFlag> dbLabels;
    if (dbLabelsOn_) {
        const auto frame = radio_.spectrum();
        const double half = frame.sampleRate * 0.5;
        const double vis0 = frame.centerHz - half;
        const double vis1 = frame.centerHz + half;
        auto consider = [&](const FreqEntry& e) {
            if (!FrequencyDatabase::regionVisible(e.region, radio_.region()) && e.layer != FreqLayer::User) return;
            const double hz = e.range ? 0.5 * (e.startHz + e.endHz) : e.frequencyHz;
            if (e.range) {
                if (e.endHz < vis0 || e.startHz > vis1) return;
            } else if (hz < vis0 || hz > vis1) {
                return;
            }
            // Prefer spot labels. Wide allocations only appear when the view is narrow enough to read them.
            if (e.range && (e.endHz - e.startHz) > frame.sampleRate * 0.85) return;
            SpectrumFlag f;
            f.frequencyHz = e.range ? std::clamp(hz, std::max(vis0, e.startHz), std::min(vis1, e.endHz)) : hz;
            f.label = e.label;
            f.index = -1;
            dbLabels.push_back(std::move(f));
        };
        for (const auto& e : radio_.freqDb().userLabels()) consider(e);
        for (const auto& e : radio_.freqDb().spots()) consider(e);
        if (dbLabels.size() < 8) {
            for (const auto& e : radio_.freqDb().allocations()) consider(e);
        }
        std::sort(dbLabels.begin(), dbLabels.end(),
                  [](const SpectrumFlag& a, const SpectrumFlag& b) { return a.frequencyHz < b.frequencyHz; });
    }
    const float h = ImGui::GetContentRegionAvail().y;
    auto hit = spectrumView_.draw(radio_.spectrum(), radio_.vfoHz(), radio_.demod().bandwidthHz, radio_.demod().mode,
                                  view_, h, flags, dbLabels);
    if (hit.flagClicked && hit.flagIndex >= 0 && hit.flagIndex < static_cast<int>(bms.size())) {
        tuneBookmark(bms[static_cast<size_t>(hit.flagIndex)]);
    } else if (hit.bandwidthChanged) {
        auto cfg = radio_.demod();
        cfg.bandwidthHz = std::clamp(hit.bandwidthHz, 200.0f, 250000.0f);
        radio_.setDemod(cfg);
    } else if (hit.tuned) {
        double hz = hit.tunedHz;
        if (!ImGui::GetIO().KeyShift) hz = snapFrequency(hz, radio_.region());
        radio_.setVfo(hz, true);
    }
    if (hit.wheelSteps != 0.0f) {
        radio_.setVfo(radio_.vfoHz() + (hit.wheelSteps > 0 ? stepHz() : -stepHz()), true);
    }
    if (hit.panned) {
        radio_.setCenter(hit.tunedHz);
    }
}

void MainWindow::setMainTab(int tab) {
    if (tab >= 0 && tab < kWorkspaceCount) setWorkspace(static_cast<Workspace>(tab));
}

void MainWindow::toggleTvFullscreen() {
    if (!window_) return;
    tvFullscreen_ = !tvFullscreen_;
    if (tvFullscreen_) {
        GLFWmonitor* monitor = glfwGetPrimaryMonitor();
        const GLFWvidmode* mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
        if (monitor && mode) {
            glfwSetWindowMonitor(window_, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
            return;
        }
        tvFullscreen_ = false;
    }
    glfwSetWindowMonitor(window_, nullptr, 80, 60, session_.windowW > 800 ? session_.windowW : 1440,
                         session_.windowH > 600 ? session_.windowH : 900, 0);
}

void MainWindow::toggleStationFavourite(const std::string& name, double hz, DemodMode mode, float bandwidthHz,
                                        const std::string& group) {
    for (const auto& bookmark : radio_.bookmarks().all()) {
        if (std::fabs(bookmark.frequencyHz - hz) < 1500.0 && bookmark.favourite) {
            Bookmark updated = bookmark;
            updated.favourite = false;
            radio_.bookmarks().update(updated);
            radio_.bookmarks().save(bookmarksPath());
            return;
        }
    }
    Bookmark bookmark;
    bookmark.name = name;
    bookmark.frequencyHz = hz;
    bookmark.mode = mode;
    bookmark.bandwidthHz = bandwidthHz;
    bookmark.favourite = true;
    bookmark.group = group;
    radio_.bookmarks().add(bookmark);
    radio_.bookmarks().save(bookmarksPath());
}

void MainWindow::enterDabTab() {
    if (explorerOwnsDongle()) return;
    dab_.loadSavedScan();
    if (dabTabEntered_ && dab_.active()) return;
#ifndef _WIN32
    if (sdrDriverHeld() && !drivers_.switching()) requestSdrDriver();
    else if (!drivers_.switching() && !radio_.hardwareConnected()) radio_.autoConnect();
#else
    if (!sdrDriverHeld() && !drivers_.switching() && !radio_.hardwareConnected()) radio_.autoConnect();
#endif
    dab_.enter();
    dabTabEntered_ = true;
}

void MainWindow::leaveDabTab() {
    dab_.leave();
    dabTabEntered_ = false;
}

void MainWindow::drawSidebar() {
    const float quickH = 240.0f;
    ImGui::BeginChild("sidebar_main", ImVec2(0, -quickH), false);
    if (sidebarTab_ == 1) drawAdvanced();
    else drawBasic();
    ImGui::EndChild();
    ImGui::Separator();
    ImGui::BeginChild("sidebar_quick", ImVec2(0, 0), false);
    drawQuickList();
    ImGui::EndChild();
}

void MainWindow::drawBasic() {
    ImGui::BeginChild("basic_scroll", ImVec2(0, 0), false);
    drawDriverNotice();
    ImGui::TextUnformatted("Region");
    const Region regions[] = {Region::UkEu, Region::UsNa, Region::All};
    for (int i = 0; i < 3; ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        const bool on = radio_.region() == regions[i];
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.66f, 1));
        if (ImGui::Button(regionName(regions[i]))) applyRegion(regions[i]);
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
    }

    const float half = (ImGui::GetContentRegionAvail().x - 8.0f) * 0.5f;
    if (ImGui::Button("Scan All Bands", ImVec2(half, 0))) {
        radio_.startAllBandScan();
        drawerOpen_ = true;
        drawerTab_ = 0;
        scanView_ = 0;
    }
    ImGui::SameLine();
    if (ImGui::Button("Full Spectrum", ImVec2(-1, 0))) {
        radio_.startFullSpectrumScan();
        drawerOpen_ = true;
        drawerTab_ = 0;
    }
    bool watch = radio_.continuousWatch();
    if (ImGui::Checkbox("Continuous Watch", &watch)) radio_.setContinuousWatch(watch);
    ImGui::SameLine();
    if (ImGui::Button("Hunt Digital")) {
        radio_.startDigitalHunt();
        drawerOpen_ = true;
        drawerTab_ = 3;
    }

    auto bands = bandPlansFor(radio_.region());
    std::vector<const char*> names;
    names.reserve(bands.size());
    int current = 0;
    for (int i = 0; i < static_cast<int>(bands.size()); ++i) {
        names.push_back(bands[static_cast<size_t>(i)].name.c_str());
        if (bands[static_cast<size_t>(i)].id == radio_.activeBandId()) current = i;
    }
    ImGui::PushItemWidth(-1.0f);
    if (!names.empty() && ImGui::BeginCombo("##band", bands[static_cast<size_t>(current)].name.c_str())) {
        for (int i = 0; i < static_cast<int>(bands.size()); ++i) {
            ImGui::PushID(i);
            const bool sel = i == current;
            if (ImGui::Selectable(bands[static_cast<size_t>(i)].name.c_str(), sel)) {
                current = i;
                radio_.applyBand(bands[static_cast<size_t>(i)]);
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::PopItemWidth();
    if (ImGui::Button("Seek -", ImVec2(70, 0))) radio_.startSeek(-1);
    ImGui::SameLine();
    if (ImGui::Button("Seek +", ImVec2(70, 0))) radio_.startSeek(1);
    ImGui::SameLine();
    if (ImGui::Button("Scan Band")) {
        radio_.stopAutomation();
        radio_.startBandScan();
        drawerOpen_ = true;
        drawerTab_ = 0;
    }
    ImGui::SameLine();
    if (ImGui::Button("Lockout")) radio_.addLockout(radio_.vfoHz());
    ImGui::SameLine();
    if (ImGui::Button("* Save")) saveBookmark();

    drawExplainer();
    float snr = radio_.seekSnrDb();
    if (ImGui::SliderFloat("Seek SNR", &snr, 4.0f, 30.0f, "%.0f dB")) radio_.setSeekSnrDb(snr);

    ImGui::Spacing();
    const bool wav = radio_.audioRecorder().recording();
    const bool iq = radio_.iqRecorder().recording();
    if (ImGui::Button(wav ? "Stop Audio" : "Record Audio (WAV)")) {
        if (wav) radio_.audioRecorder().stop();
        else radio_.startAudioRecording();
    }
    ImGui::SameLine();
    if (ImGui::Button(iq ? "Stop IQ" : "Record IQ")) {
        if (iq) radio_.iqRecorder().stop();
        else radio_.startIqRecording();
    }
    if (wav) {
        ImGui::Text("WAV  %.1f s   %.1f KB", radio_.audioRecorder().durationSec(),
                    radio_.audioRecorder().bytesWritten() / 1024.0);
    }
    if (iq) {
        ImGui::Text("IQ  %.1f s   %.1f KB", radio_.iqRecorder().durationSec(),
                    radio_.iqRecorder().bytesWritten() / 1024.0);
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Favourites");
    ImGui::BeginChild("favs", ImVec2(0, 72), false);
    const auto favourites = radio_.bookmarks().favourites();
    for (int i = 0; i < static_cast<int>(favourites.size()); ++i) {
        const auto& b = favourites[static_cast<size_t>(i)];
        ImGui::PushID(i);
        ImGui::PushID(b.id.c_str());
        char lab[96];
        std::snprintf(lab, sizeof(lab), "%s   %.4f", b.name.c_str(), b.frequencyHz / 1e6);
        if (ImGui::Selectable(lab)) tuneBookmark(b);
        ImGui::PopID();
        ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::EndChild();
}

void MainWindow::drawAdvanced() {
    ImGui::TextUnformatted("Hardware");
    const char* sources[] = {"NESDR SMArt v5", "IQ file"};
    ImGui::PushItemWidth(-1.0f);
    ImGui::TextUnformatted("Source");
    if (ImGui::Combo("##source", &sourceIndex_, sources, 2)) {
        if (sourceIndex_ == 0) {
            radio_.noteManualSource(SourceKind::RtlSdr);
            if (sdrDriverHeld() && !drivers_.switching()) requestSdrDriver();
            else if (!drivers_.switching()) radio_.autoConnect();
        }
    }
    auto devices = radio_.devices().listRtlDevices();
    if (!devices.empty()) {
        std::vector<const char*> dn;
        for (auto& d : devices) dn.push_back(d.name.c_str());
        ImGui::TextUnformatted("Device");
        ImGui::Combo("##device", &rtlIndex_, dn.data(), static_cast<int>(dn.size()));
    } else {
        ImGui::TextDisabled("%s", radio_.devices().rtlStatus().c_str());
    }
    const auto& rates = supportedSampleRates();
    int rateIdx = 0;
    for (int i = 0; i < static_cast<int>(rates.size()); ++i) {
        if (std::fabs(rates[static_cast<size_t>(i)] - radio_.sampleRate()) < 1.0) rateIdx = i;
    }
    char rateLabel[32];
    std::snprintf(rateLabel, sizeof(rateLabel), "%.3f MSPS", radio_.sampleRate() / 1e6);
    ImGui::TextUnformatted("Sample rate");
    if (ImGui::BeginCombo("##rate", rateLabel)) {
        for (int i = 0; i < static_cast<int>(rates.size()); ++i) {
            ImGui::PushID(i);
            char lab[32];
            std::snprintf(lab, sizeof(lab), "%.3f MSPS", rates[static_cast<size_t>(i)] / 1e6);
            if (ImGui::Selectable(lab, i == rateIdx)) radio_.setSampleRate(rates[static_cast<size_t>(i)]);
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    bool gainAuto = radio_.gainAuto();
    if (ImGui::Checkbox("Auto RF gain", &gainAuto)) radio_.setGainAuto(gainAuto);
    bool rtlAgc = radio_.rtlAgc();
    if (ImGui::Checkbox("RTL AGC", &rtlAgc)) radio_.setRtlAgc(rtlAgc);
    auto steps = radio_.gainSteps();
    float gain = radio_.gainDb();
    int gi = 0;
    for (int i = 0; i < static_cast<int>(steps.size()); ++i) {
        if (std::fabs(steps[static_cast<size_t>(i)] - gain) < 0.05f) gi = i;
    }
    if (!gainAuto && !steps.empty()) {
        if (ImGui::SliderInt("RF gain step", &gi, 0, static_cast<int>(steps.size()) - 1)) {
            radio_.setGainDb(steps[static_cast<size_t>(gi)]);
        }
        ImGui::SameLine();
        ImGui::Text("%.1f dB", radio_.gainDb());
    }
    int ppm = radio_.ppm();
    if (ImGui::SliderInt("PPM", &ppm, -50, 50)) radio_.setPpm(ppm);
    int ds = static_cast<int>(radio_.directSampling());
    ImGui::TextUnformatted("Direct sampling");
    if (ImGui::Combo("##ds", &ds, "Off\0I branch\0Q branch\0")) {
        radio_.setDirectSampling(static_cast<DirectSampling>(ds));
    }
    bool offset = radio_.offsetTuning();
    if (ImGui::Checkbox("Offset tuning", &offset)) radio_.setOffsetTuning(offset);

    ImGui::Separator();
    ImGui::TextUnformatted("Decoders");
    auto tog = radio_.decoderToggles();
    if (ImGui::Checkbox("Auto-Detect & Decode", &tog.autoDetect)) radio_.setDecoderToggles(tog);
    if (ImGui::Checkbox("RDS", &tog.rds)) radio_.setDecoderToggles(tog);
    ImGui::SameLine();
    if (ImGui::Checkbox("CW", &tog.cw)) radio_.setDecoderToggles(tog);
    ImGui::SameLine();
    if (ImGui::Checkbox("APRS", &tog.aprs)) radio_.setDecoderToggles(tog);
    if (ImGui::Checkbox("POCSAG", &tog.pocsag)) radio_.setDecoderToggles(tog);
    ImGui::SameLine();
    if (ImGui::Checkbox("RTTY", &tog.rtty)) radio_.setDecoderToggles(tog);
    ImGui::SameLine();
    if (ImGui::Checkbox("ADS-B", &tog.adsb)) radio_.setDecoderToggles(tog);

    ImGui::Separator();
    ImGui::TextUnformatted("Demod / DSP");
    auto clean = radio_.clean();
    if (ImGui::Checkbox("Auto Clean##adv", &clean.autoClean)) radio_.setClean(clean);
    if (ImGui::Checkbox("IQ noise blanker", &clean.noiseBlanker)) radio_.setClean(clean);
    if (ImGui::Checkbox("Adaptive IF", &clean.adaptiveIf)) radio_.setClean(clean);
    if (ImGui::Checkbox("WFM 15 kHz MPX low-pass", &clean.mpxLowpass)) radio_.setClean(clean);
    if (ImGui::Checkbox("Adaptive hi-cut", &clean.adaptiveHiCut)) radio_.setClean(clean);
    if (ImGui::Checkbox("Soft squelch", &clean.softSquelch)) radio_.setClean(clean);
    if (ImGui::Checkbox("Auto AFC", &clean.autoAfc)) radio_.setClean(clean);
    if (ImGui::Checkbox("ADC clip-guard", &clean.clipGuard)) radio_.setClean(clean);
    int nr = static_cast<int>(clean.nr);
    if (ImGui::Combo("Audio NR", &nr, "Off\0Auto\0Light\0Medium\0Strong\0")) {
        clean.nr = static_cast<NrMode>(nr);
        radio_.setClean(clean);
    }
    if (ImGui::SliderFloat("Manual hi-cut Hz", &clean.manualHiCutHz, 2500.0f, 16000.0f, "%.0f")) radio_.setClean(clean);
    if (ImGui::SliderFloat("Manual IF Hz (0 = auto)", &clean.manualIfHz, 0.0f, 220000.0f, "%.0f")) radio_.setClean(clean);
    auto cfg = radio_.demod();
    ImGui::TextUnformatted("Bandwidth Hz");
    if (ImGui::SliderFloat("##bw", &cfg.bandwidthHz, 200.0f, 250000.0f, "%.0f")) radio_.setDemod(cfg);
    bool afc = radio_.afc();
    if (ImGui::Checkbox("AFC lock", &afc)) radio_.setAfc(afc);
    int deemph = cfg.deemphasisUs > 60.0f ? 1 : 0;
    ImGui::TextUnformatted("De-emphasis");
    if (ImGui::Combo("##deemph", &deemph, "50 us\0 75 us\0")) {
        cfg.deemphasisUs = deemph ? 75.0f : 50.0f;
        radio_.setDemod(cfg);
    }
    if (ImGui::SliderFloat("AGC speed", &cfg.agcSpeed, 0.0f, 1.0f, "%.2f")) radio_.setDemod(cfg);
    auto outs = audio_.listPlaybackDevices();
    if (!outs.empty()) {
        std::vector<const char*> names;
        for (auto& d : outs) names.push_back(d.name.c_str());
        ImGui::TextUnformatted("Audio output");
        if (ImGui::Combo("##audio", &audioDevice_, names.data(), static_cast<int>(names.size()))) {
            audio_.stop();
            audio_.start(audioDevice_, [this](float* out, size_t n) { return pullOutputAudio(out, n); });
        }
    }

    ImGui::Separator();
    ImGui::TextUnformatted("FFT / Waterfall");
    auto sc = radio_.spectrumConfig();
    int fftPow = 12;
    for (int p = 10; p <= 14; ++p) if ((1 << p) == sc.fftSize) fftPow = p;
    if (ImGui::SliderInt("FFT size", &fftPow, 10, 14)) {
        sc.fftSize = 1 << fftPow;
        radio_.setSpectrumConfig(sc);
    }
    ImGui::SameLine();
    ImGui::Text("%d", sc.fftSize);
    if (ImGui::SliderFloat("Averaging", &sc.averaging, 0.0f, 0.95f)) radio_.setSpectrumConfig(sc);
    if (ImGui::Checkbox("Peak hold", &view_.peakHold)) {
        sc.peakHold = view_.peakHold;
        radio_.setSpectrumConfig(sc);
    }
    if (ImGui::SliderFloat("dB min", &view_.dbMin, -140.0f, -40.0f)) {}
    if (ImGui::SliderFloat("dB max", &view_.dbMax, -40.0f, 10.0f)) {}
    ImGui::TextUnformatted("Palette");
    if (ImGui::Combo("##palette", &paletteIndex_, "Classic\0Viridis\0Plasma\0Grayscale\0")) {
        view_.palette = static_cast<WaterfallPalette>(paletteIndex_);
        spectrumView_.setPalette(view_.palette);
    }
    if (ImGui::Button("Reset zoom")) {
        view_.zoom = 1.0f;
        view_.pan = 0.0f;
    }

    ImGui::Separator();
    ImGui::TextUnformatted("Custom scanner");
    ImGui::InputText("Start MHz", scanStart_, sizeof(scanStart_));
    ImGui::InputText("End MHz", scanEnd_, sizeof(scanEnd_));
    ImGui::InputText("Step kHz", scanStep_, sizeof(scanStep_));
    static float dwell = 0.25f;
    static bool pause = true;
    ImGui::SliderFloat("Dwell s", &dwell, 0.05f, 2.0f);
    ImGui::Checkbox("Pause on activity", &pause);
    if (ImGui::Button("Start custom scan")) {
        ScannerConfig scn;
        scn.startHz = std::atof(scanStart_) * 1e6;
        scn.endHz = std::atof(scanEnd_) * 1e6;
        scn.stepHz = std::atof(scanStep_) * 1e3;
        scn.dwellSec = dwell;
        scn.pauseOnActivity = pause;
        scn.mode = radio_.demod().mode;
        scn.snrThresholdDb = radio_.seekSnrDb();
        radio_.scanner().configure(scn);
        radio_.startScanner();
    }
    ImGui::SameLine();
    if (ImGui::Button("Stop scan")) {
        radio_.stopScanner();
        radio_.stopSeekScan();
    }

    ImGui::TextUnformatted("Lockout list");
    int removeAt = -1;
    const auto& locks = radio_.lockouts();
    for (int i = 0; i < static_cast<int>(locks.size()); ++i) {
        ImGui::PushID(i);
        ImGui::Text("%.4f MHz", locks[static_cast<size_t>(i)] / 1e6);
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove")) removeAt = i;
        ImGui::PopID();
    }
    if (removeAt >= 0) radio_.removeLockout(locks[static_cast<size_t>(removeAt)]);
    if (ImGui::Button("Clear lockouts")) radio_.clearLockouts();

    ImGui::Separator();
    ImGui::InputText("Recordings folder", recPath_, sizeof(recPath_));
    if (ImGui::Button("Apply recordings folder")) radio_.setRecordingsPath(recPath_);
    ImGui::InputText("IQ file", iqPath_, sizeof(iqPath_));
    ImGui::SameLine();
    if (ImGui::Button("Replay")) radio_.loadIqFile(iqPath_);
    ImGui::PopItemWidth();
}

void MainWindow::drawDrawer() {
    if (ImGui::BeginTabBar("drawer_tabs")) {
        const int wantTab = drawerForce_ >= 0 ? drawerForce_ : drawerTab_;
        const bool forceTab = drawerForce_ >= 0 || !drawerPicked_;
        ImGuiTabItemFlags scanFlags = (forceTab && wantTab == 0) ? ImGuiTabItemFlags_SetSelected : 0;
        ImGuiTabItemFlags bookFlags = (forceTab && wantTab == 1) ? ImGuiTabItemFlags_SetSelected : 0;
        ImGuiTabItemFlags recFlags = (forceTab && wantTab == 2) ? ImGuiTabItemFlags_SetSelected : 0;
        if (ImGui::BeginTabItem("Scan History", nullptr, scanFlags)) {
            drawerTab_ = 0;
            drawerPicked_ = true;
            if (ImGui::RadioButton("Current Scan", scanView_ == 0)) scanView_ = 0;
            ImGui::SameLine();
            if (ImGui::RadioButton("Master Log (All Scans)", scanView_ == 1)) scanView_ = 1;
            ImGui::SameLine();
            if (ImGui::RadioButton("Past Sessions", scanView_ == 2)) scanView_ = 2;
            const char* sorts[] = {"Signal Strength", "Content Category", "Frequency / Wavelength", "Band", "Hit Count",
                                   "Most Recent"};
            ImGui::SetNextItemWidth(180);
            ImGui::Combo("Sort", &scanSort_, sorts, 6);
            ImGui::SameLine();
            ImGui::SetNextItemWidth(180);
            ImGui::InputText("Search", scanQuery_, sizeof(scanQuery_));
            const char* cats[] = {"All",          "Broadcast FM", "Voice",         "Aviation",     "Marine",
                                  "Weather",      "Morse / CW",   "APRS / Packet", "POCSAG Pager", "ADS-B Aircraft",
                                  "RTTY / Digital", "ISM / Telemetry", "Unknown"};
            for (int i = 0; i < 13; ++i) {
                if (i) ImGui::SameLine();
                ImGui::PushID(i);
                const bool on = scanCategory_ == cats[i];
                if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.66f, 1));
                if (ImGui::SmallButton(cats[i])) scanCategory_ = cats[i];
                if (on) ImGui::PopStyleColor();
                ImGui::PopID();
            }
            std::vector<ScanSignal> rows;
            if (scanView_ == 0) rows = radio_.currentScanSignals();
            else if (scanView_ == 1) rows = radio_.scanHistory().master();
            else {
                auto sessions = radio_.scanHistory().sessions();
                if (!sessions.empty()) {
                    scanSession_ = std::clamp(scanSession_, 0, static_cast<int>(sessions.size()) - 1);
                    ImGui::SetNextItemWidth(260);
                    if (ImGui::BeginCombo("Session", sessions[static_cast<size_t>(scanSession_)].started.c_str())) {
                        for (int i = 0; i < static_cast<int>(sessions.size()); ++i) {
                            ImGui::PushID(i);
                            if (ImGui::Selectable(sessions[static_cast<size_t>(i)].started.c_str(), i == scanSession_))
                                scanSession_ = i;
                            ImGui::PopID();
                        }
                        ImGui::EndCombo();
                    }
                    rows = sessions[static_cast<size_t>(scanSession_)].signals;
                }
            }
            for (auto& row : rows) radio_.freqDb().enrich(row, radio_.region());
            rows = ScanHistoryStore::filtered(rows, scanCategory_, scanQuery_);
            rows = ScanHistoryStore::sorted(std::move(rows), static_cast<ScanSort>(scanSort_));
            if (ImGui::Button("Export CSV")) {
                ScanHistoryStore::exportCsv(radio_.scanHistory().directory() / "scan-export.csv", rows);
            }
            ImGui::SameLine();
            if (ImGui::Button("Export JSON")) {
                ScanHistoryStore::exportJson(radio_.scanHistory().directory() / "scan-export.json", rows);
            }
            ImGui::SameLine();
            ImGui::Text("%d signals", static_cast<int>(rows.size()));
            if (ImGui::BeginTable("scanhist", 10, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
                ImGui::TableSetupColumn("MHz");
                ImGui::TableSetupColumn("Label");
                ImGui::TableSetupColumn("Wave");
                ImGui::TableSetupColumn("Band");
                ImGui::TableSetupColumn("Content");
                ImGui::TableSetupColumn("dBFS");
                ImGui::TableSetupColumn("S");
                ImGui::TableSetupColumn("SNR");
                ImGui::TableSetupColumn("Hits");
                ImGui::TableSetupColumn("Actions");
                ImGui::TableHeadersRow();
                for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
                    const auto& h = rows[static_cast<size_t>(i)];
                    ImGui::PushID(i);
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    const bool selected = scanSelected_ == i;
                    char freqLab[32];
                    std::snprintf(freqLab, sizeof(freqLab), "%.4f", h.frequencyHz / 1e6);
                    if (ImGui::Selectable(freqLab, selected,
                                          ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
                        scanSelected_ = i;
                        radio_.tuneSignal(h);
                    }
                    if (ImGui::IsItemHovered() && !h.dbDescription.empty()) {
                        ImGui::SetTooltip("%s\n%s", h.dbLabel.c_str(), h.dbDescription.c_str());
                    }
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(h.dbLabel.empty() ? "-" : h.dbLabel.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(h.wavelength.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(h.bandName.c_str());
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(h.category.c_str());
                    if (!h.decoded.empty()) {
                        std::string one = h.decoded;
                        if (one.size() > 46) one = one.substr(0, 46) + "...";
                        ImGui::TextUnformatted(one.c_str());
                    }
                    ImGui::TableNextColumn();
                    ImGui::Text("%.1f", h.peakDbfs);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(h.sUnit.c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%.0f", h.snrDb);
                    ImGui::TableNextColumn();
                    ImGui::Text("%d", h.hitCount);
                    ImGui::TableNextColumn();
                    if (ImGui::SmallButton("Tune")) radio_.tuneSignal(h);
                    ImGui::SameLine();
                    if (ImGui::SmallButton("*")) {
                        Bookmark bm;
                        bm.name = h.channelName.empty() ? h.wavelength : h.channelName;
                        bm.frequencyHz = h.frequencyHz;
                        bm.mode = h.mode;
                        bm.bandwidthHz = h.bandwidthHz;
                        bm.group = h.category;
                        radio_.bookmarks().add(bm);
                        radio_.bookmarks().save(bookmarksPath());
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Lock")) radio_.addLockout(h.frequencyHz);
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            if (scanSelected_ >= 0 && scanSelected_ < static_cast<int>(rows.size())) {
                const auto& sel = rows[static_cast<size_t>(scanSelected_)];
                ImGui::Separator();
                ImGui::TextWrapped("%s  —  %s", sel.dbLabel.empty() ? "Unlabelled hit" : sel.dbLabel.c_str(),
                                   sel.dbDescription.empty() ? "No database explanation for this hit yet."
                                                             : sel.dbDescription.c_str());
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Bookmarks & Channels", nullptr, bookFlags)) {
            drawerTab_ = 1;
            drawerPicked_ = true;
            ImGui::SetNextItemWidth(180);
            ImGui::InputText("Search", bookmarkQuery_, sizeof(bookmarkQuery_));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(140);
            ImGui::InputText("Group", bookmarkGroup_, sizeof(bookmarkGroup_));
            ImGui::SameLine();
            if (ImGui::Button("Export JSON")) radio_.bookmarks().exportJson(configDir() / "bookmarks-export.json");
            ImGui::SameLine();
            if (ImGui::Button("Export CSV")) radio_.bookmarks().exportCsv(configDir() / "bookmarks-export.csv");
            ImGui::SameLine();
            if (ImGui::Button("Import JSON")) radio_.bookmarks().importJson(configDir() / "bookmarks-export.json");

            ImGui::BeginChild("bmlist", ImVec2(ImGui::GetContentRegionAvail().x * 0.48f, 0), true);
            ImGui::TextUnformatted("Bookmarks");
            auto found = radio_.bookmarks().search(bookmarkQuery_, bookmarkGroup_);
            if (bookmarkGroup_[0] == 0) found = radio_.bookmarks().search(bookmarkQuery_);
            else {
                found.erase(std::remove_if(found.begin(), found.end(), [&](const Bookmark& b) {
                                return b.group.find(bookmarkGroup_) == std::string::npos;
                            }),
                            found.end());
            }
            for (int bookmarkIndex = 0; bookmarkIndex < static_cast<int>(found.size()); ++bookmarkIndex) {
                const auto& b = found[static_cast<size_t>(bookmarkIndex)];
                ImGui::PushID(bookmarkIndex);
                ImGui::PushID(b.id.c_str());
                char lab[128];
                std::snprintf(lab, sizeof(lab), "%s  %s  %.4f", b.name.c_str(), b.channel.c_str(), b.frequencyHz / 1e6);
                if (ImGui::Selectable(lab)) tuneBookmark(b);
                ImGui::PopID();
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::SameLine();
            ImGui::BeginChild("stdch", ImVec2(0, 0), true);
            ImGui::TextUnformatted("Standard channels");
            const auto channels = standardChannelsFor(radio_.region());
            for (int channelIndex = 0; channelIndex < static_cast<int>(channels.size()); ++channelIndex) {
                const auto& ch = channels[static_cast<size_t>(channelIndex)];
                ImGui::PushID(channelIndex);
                ImGui::PushID(ch.id.c_str());
                char lab[128];
                std::snprintf(lab, sizeof(lab), "%s  %s  %.4f", ch.label.c_str(), ch.name.c_str(), ch.frequencyHz / 1e6);
                if (ImGui::Selectable(lab, false, 0, ImVec2(ImGui::GetContentRegionAvail().x - 36, 0))) {
                    auto cfg = radio_.demod();
                    cfg.mode = ch.mode;
                    cfg.bandwidthHz = ch.bandwidthHz;
                    radio_.setDemod(cfg);
                    radio_.setVfo(ch.frequencyHz, true);
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("*")) {
                    Bookmark bm;
                    bm.name = ch.name;
                    bm.channel = ch.label;
                    bm.group = ch.group;
                    bm.frequencyHz = ch.frequencyHz;
                    bm.mode = ch.mode;
                    bm.bandwidthHz = ch.bandwidthHz;
                    radio_.bookmarks().add(bm);
                    radio_.bookmarks().save(bookmarksPath());
                }
                ImGui::PopID();
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Recordings", nullptr, recFlags)) {
            drawerTab_ = 2;
            drawerPicked_ = true;
            auto wavs = listAudioRecordings(radio_.recordingsPath());
            auto iqs = listIqRecordings(radio_.recordingsPath());
            ImGui::Text("Folder: %s", radio_.recordingsPath().string().c_str());
            if (ImGui::BeginTable("recs", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 90))) {
                ImGui::TableSetupColumn("File");
                ImGui::TableSetupColumn("Play");
                ImGui::TableSetupColumn("Size");
                ImGui::TableHeadersRow();
                for (int wavIndex = 0; wavIndex < static_cast<int>(wavs.size()); ++wavIndex) {
                    const auto& r = wavs[static_cast<size_t>(wavIndex)];
                    // IQ wav captures are stereo; still list audio wavs here.
                    ImGui::PushID(wavIndex);
                    ImGui::PushID(r.path.string().c_str());
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(r.name.c_str());
                    ImGui::TableNextColumn();
                    if (ImGui::SmallButton("Play")) {
                        radio_.audioPlayer().load(r.path);
                        radio_.audioPlayer().play();
                    }
                    ImGui::PopID();
                    ImGui::PopID();
                    ImGui::TableNextColumn();
                    ImGui::Text("%.1f KB", r.bytes / 1024.0);
                }
                ImGui::EndTable();
            }
            if (radio_.audioPlayer().loaded()) {
                if (ImGui::Button("Pause")) radio_.audioPlayer().pause();
                ImGui::SameLine();
                if (ImGui::Button("Stop play")) radio_.audioPlayer().stop();
                playerSeek_ = static_cast<float>(radio_.audioPlayer().progress());
                if (ImGui::SliderFloat("Scrub", &playerSeek_, 0.0f, 1.0f)) {
                    radio_.audioPlayer().seekFraction(playerSeek_);
                }
            }
            ImGui::Separator();
            ImGui::TextUnformatted("IQ captures");
            for (int iqIndex = 0; iqIndex < static_cast<int>(iqs.size()); ++iqIndex) {
                const auto& r = iqs[static_cast<size_t>(iqIndex)];
                ImGui::PushID(iqIndex);
                ImGui::PushID(r.path.string().c_str());
                ImGui::TextUnformatted(r.name.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Replay IQ in Spectrum")) radio_.loadIqFile(r.path);
                ImGui::PopID();
                ImGui::PopID();
            }
            ImGui::EndTabItem();
        }
        ImGuiTabItemFlags msgFlags = (forceTab && wantTab == 3) ? ImGuiTabItemFlags_SetSelected : 0;
        if (ImGui::BeginTabItem("Messages / Decoders", nullptr, msgFlags)) {
            drawerTab_ = 3;
            drawerPicked_ = true;
            ImGui::SetNextItemWidth(180);
            ImGui::InputText("Search messages", msgQuery_, sizeof(msgQuery_));
            const char* protos[] = {"All", "RDS", "CW", "APRS", "POCSAG", "RTTY", "ADS-B"};
            for (int i = 0; i < 7; ++i) {
                ImGui::SameLine();
                ImGui::PushID(i);
                const bool on = msgProtocol_ == protos[i];
                if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.66f, 1));
                if (ImGui::SmallButton(protos[i])) msgProtocol_ = protos[i];
                if (on) ImGui::PopStyleColor();
                ImGui::PopID();
            }
            auto msgs = radio_.decodedMessages();
            if (ImGui::Button("Export Messages")) {
                std::vector<ScanSignal> dummy;
                (void)dummy;
                std::ofstream out(radio_.scanHistory().directory() / "messages-export.txt");
                for (const auto& m : msgs) {
                    out << m.timestamp << "  " << m.protocol << "  " << m.frequencyHz / 1e6 << "  " << m.text << "\n";
                }
            }
            ImGui::SameLine();
            if (ImGui::Button("Clear")) radio_.clearDecodedMessages();
            if (ImGui::BeginTable("msgs", 6, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Time");
                ImGui::TableSetupColumn("MHz");
                ImGui::TableSetupColumn("Protocol");
                ImGui::TableSetupColumn("SNR");
                ImGui::TableSetupColumn("Message");
                ImGui::TableSetupColumn("Tune");
                ImGui::TableHeadersRow();
                const std::string q = msgQuery_;
                for (int i = static_cast<int>(msgs.size()) - 1; i >= 0; --i) {
                    const auto& m = msgs[static_cast<size_t>(i)];
                    if (msgProtocol_ != "All" && m.protocol != msgProtocol_) continue;
                    if (!q.empty() && m.text.find(q) == std::string::npos && m.protocol.find(q) == std::string::npos)
                        continue;
                    ImGui::TableNextRow();
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(m.timestamp.c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%.4f", m.frequencyHz / 1e6);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(m.protocol.c_str());
                    ImGui::TableNextColumn();
                    ImGui::Text("%.0f dB  %.1f dBFS", m.snrDb, m.strengthDb);
                    ImGui::TableNextColumn();
                    ImGui::TextUnformatted(m.text.c_str());
                    ImGui::TableNextColumn();
                    ImGui::PushID(i);
                    if (ImGui::SmallButton("Tune")) radio_.setVfo(m.frequencyHz, true);
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        ImGuiTabItemFlags dbFlags = (forceTab && wantTab == 4) ? ImGuiTabItemFlags_SetSelected : 0;
        if (ImGui::BeginTabItem("Frequency DB", nullptr, dbFlags)) {
            drawerTab_ = 4;
            drawerPicked_ = true;
            drawFreqBrowser();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
        if (drawerForce_ >= 0) {
            drawerTab_ = drawerForce_;
            drawerPicked_ = true;
            drawerForce_ = -1;
        }
    }
}

void MainWindow::drawScanBar() {
    if (!radio_.automationActive() && !radio_.automationPaused() && radio_.automationKind().empty()) return;
    ImGui::BeginChild("scanbar", ImVec2(0, 36), true);
    const char* phase = radio_.automationActive() ? radio_.automationKind().c_str() : "Scan complete";
    ImGui::Text("%s  |  %s  |  %.4f MHz  %s  |  hits %d  |  msgs %d", phase,
                radio_.automationBand().c_str(), radio_.vfoHz() / 1e6, radio_.automationWavelength().c_str(),
                radio_.automationHits(), static_cast<int>(radio_.decodedMessages().size()));
    ImGui::SameLine();
    ImGui::ProgressBar(radio_.automationProgress(), ImVec2(140, 0));
    if (radio_.automationActive() || radio_.automationPaused()) {
        ImGui::SameLine();
        if (radio_.automationPaused()) {
            if (ImGui::SmallButton("Resume")) radio_.resumeAutomation();
        } else if (ImGui::SmallButton("Pause")) {
            radio_.pauseAutomation();
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Stop")) radio_.stopAutomation();
    }
    ImGui::EndChild();
}

void MainWindow::tickDemo() {
    if (demoV6_) {
        namespace fs = std::filesystem;
        if (demoStage_ == 1 && !dvbt_.status().scanning && !dvbt_.services().empty()) {
            dvbt_.play("BBC One");
            demoStage_ = 2;
        }
        if (demoStage_ == 2 && glfwGetTime() - demoStarted_ > 1.6) {
            std::ofstream("/tmp/nesdr-v6-dvbt-ready") << "ready\n";
            demoStage_ = 3;
        }
        if (demoStage_ == 3 && fs::exists("/tmp/nesdr-v6-show-analog")) {
            tvMode_ = 1;
            enterAnalogMode();
            demoStage_ = 4;
            demoStarted_ = glfwGetTime();
        }
        if (demoStage_ == 4 && glfwGetTime() - demoStarted_ > 0.8) {
            std::ofstream("/tmp/nesdr-v6-analog-ready") << "ready\n";
            demoStage_ = 5;
        }
        return;
    }
    if (demoV5_) {
        namespace fs = std::filesystem;
        if (demoStage_ == 1 && glfwGetTime() - demoStarted_ > 0.8) {
            std::ofstream("/tmp/nesdr-v5-dab-ready") << "ready\n";
            demoStage_ = 2;
        }
        if (demoStage_ == 2 && fs::exists("/tmp/nesdr-v5-show-civilian")) {
            setWorkspace(Workspace::Fm);
            civCountry_ = "All";
            civBand_ = "All";
            civQuery_[0] = 0;
            civFilterKey_.clear();
            refreshCivilianFilter();
            std::ofstream("/tmp/nesdr-v5-civilian-ready") << "ready\n";
            demoStage_ = 3;
        }
        return;
    }
    if (demoV4_) {
        namespace fs = std::filesystem;
        if (demoStage_ == 1 && glfwGetTime() - demoStarted_ > 1.2) {
            drawerTab_ = 0;
            drawerForce_ = 0;
            drawerPicked_ = false;
            drawerOpen_ = true;
            scanSelected_ = 0;
            std::ofstream("/tmp/nesdr-v4-explainer-ready") << "ready\n";
            demoStage_ = 2;
        }
        if (demoStage_ == 2 && fs::exists("/tmp/nesdr-v4-show-freqdb")) {
            drawerTab_ = 4;
            drawerForce_ = 4;
            drawerPicked_ = false;
            drawerOpen_ = true;
            drawerHeight_ = 400.0f;
            freqQuery_[0] = 0;
            freqCategory_ = "All";
            freqLayer_ = "EiBi";
            std::ofstream("/tmp/nesdr-v4-freqdb-ready") << "ready\n";
            demoStage_ = 3;
        }
        return;
    }
    if (!demoV3_) return;
    namespace fs = std::filesystem;
    if (demoStage_ == 1 && !radio_.automationActive()) {
        scanView_ = 1;
        scanSort_ = 0;
        drawerTab_ = 0;
        drawerForce_ = 0;
        drawerPicked_ = false;
        drawerOpen_ = true;
        std::ofstream("/tmp/nesdr-v3-scan-ready") << "ready\n";
        demoStage_ = 2;
    }
    if (demoStage_ == 2 && fs::exists("/tmp/nesdr-v3-show-decoders")) {
        radio_.retainLatestDecodedMessages();
        drawerTab_ = 3;
        drawerForce_ = 3;
        drawerPicked_ = false;
        drawerOpen_ = true;
        std::ofstream("/tmp/nesdr-v3-decoders-ready") << "ready\n";
        demoStage_ = 3;
    }
}

void MainWindow::drawStatus() {
    const auto st = radio_.status();
    const char* badge = "No NESDR dongle connected";
    if (radio_.hardwareConnected()) badge = "NESDR connected";
    else if (sdrDriverHeld()) badge = "DVB-T driver active — switch to SDR";
    if (st.source == SourceKind::IqFile) badge = "IQ replay";
    ImGui::Text("%s   |   %s   |   centre %.4f MHz   |   noise %.0f dBFS   |   %s%s%s%s", badge, demodModeName(st.mode),
                st.centerHz / 1e6, radio_.noiseFloorDb(), radio_.seeking() ? "SEEK  " : "",
                radio_.bandScanning() ? "SCAN  " : "", st.message.empty() ? "" : "  ",
                st.message.c_str());
    ImGui::SameLine(ImGui::GetWindowWidth() - 150);
    if (ImGui::Button(drawerOpen_ ? "Hide drawer" : "Show drawer")) drawerOpen_ = !drawerOpen_;
    if (!watchingDvbt() && (sdrDriverHeld() || drivers_.switching())) {
        if (drivers_.switching()) {
            ImGui::TextUnformatted("Switching back to SDR / DAB…");
        } else if (ImGui::Button("Switch back to SDR / DAB")) {
            requestSdrDriver();
        }
    }
}

void MainWindow::applyRecommended(const FreqEntry& entry) {
    auto cfg = radio_.demod();
    if (!entry.recommendedMode.empty()) cfg.mode = demodModeFromName(entry.recommendedMode);
    if (entry.recommendedBandwidthHz > 0.0f) cfg.bandwidthHz = entry.recommendedBandwidthHz;
    radio_.setDemod(cfg);
    auto tog = radio_.decoderToggles();
    if (entry.recommendedDecoder == "RDS") tog.rds = true;
    if (entry.recommendedDecoder == "CW") tog.cw = true;
    if (entry.recommendedDecoder == "APRS") tog.aprs = true;
    if (entry.recommendedDecoder == "POCSAG") tog.pocsag = true;
    if (entry.recommendedDecoder == "RTTY") tog.rtty = true;
    if (entry.recommendedDecoder == "ADS-B") tog.adsb = true;
    radio_.setDecoderToggles(tog);
}

void MainWindow::openLabelEditor(double hz, const std::string& existingId) {
    labelHz_ = hz;
    labelId_[0] = 0;
    labelName_[0] = 0;
    labelCategory_[0] = 0;
    labelNotes_[0] = 0;
    labelExplain_[0] = 0;
    const auto users = radio_.freqDb().userLabels();
    const FreqEntry* found = nullptr;
    for (const auto& e : users) {
        if (!existingId.empty() && e.id == existingId) found = &e;
        else if (existingId.empty() && !e.range && std::fabs(e.frequencyHz - hz) <= e.toleranceHz) found = &e;
    }
    if (!found) {
        const auto hit = radio_.freqDb().lookup(hz, radio_.region());
        if (const FreqEntry* best = hit.best()) {
            std::snprintf(labelName_, sizeof(labelName_), "%s", best->label.c_str());
            std::snprintf(labelCategory_, sizeof(labelCategory_), "%s", best->category.c_str());
            std::snprintf(labelExplain_, sizeof(labelExplain_), "%s", best->description.c_str());
        }
    } else {
        std::snprintf(labelId_, sizeof(labelId_), "%s", found->id.c_str());
        std::snprintf(labelName_, sizeof(labelName_), "%s", found->label.c_str());
        std::snprintf(labelCategory_, sizeof(labelCategory_), "%s", found->category.c_str());
        std::snprintf(labelNotes_, sizeof(labelNotes_), "%s", found->notes.c_str());
        std::snprintf(labelExplain_, sizeof(labelExplain_), "%s", found->description.c_str());
        labelHz_ = found->frequencyHz > 0.0 ? found->frequencyHz : hz;
    }
    if (labelCategory_[0] == 0) std::snprintf(labelCategory_, sizeof(labelCategory_), "%s", "Utility");
    labelPopupOpen_ = true;
}

void MainWindow::drawLabelPopup() {
    if (labelPopupOpen_) {
        ImGui::OpenPopup("Label / Edit");
        labelPopupOpen_ = false;
    }
    if (ImGui::BeginPopupModal("Label / Edit", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Frequency %.6f MHz", labelHz_ / 1e6);
        ImGui::InputText("Label", labelName_, sizeof(labelName_));
        ImGui::InputText("Category", labelCategory_, sizeof(labelCategory_));
        ImGui::InputText("Notes", labelNotes_, sizeof(labelNotes_));
        ImGui::InputTextMultiline("Explanation", labelExplain_, sizeof(labelExplain_), ImVec2(420, 90));
        if (ImGui::Button("Save label")) {
            FreqEntry e;
            e.id = labelId_;
            e.frequencyHz = labelHz_;
            e.label = labelName_;
            e.category = labelCategory_;
            e.notes = labelNotes_;
            e.description = labelExplain_[0] ? labelExplain_ : labelNotes_;
            e.region = "Global";
            e.toleranceHz = 2500.0;
            e.recommendedMode = demodModeName(radio_.demod().mode);
            e.recommendedBandwidthHz = radio_.demod().bandwidthHz;
            radio_.freqDb().upsertUserLabel(e);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (labelId_[0] && ImGui::Button("Delete")) {
            radio_.freqDb().removeUserLabel(labelId_);
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
}

void MainWindow::drawExplainer() {
    ImGui::Separator();
    ImGui::TextUnformatted("What Is This Frequency?");
    const auto hit = radio_.freqDb().lookup(radio_.vfoHz(), radio_.region());
    const FreqEntry* best = hit.best();
    if (best) {
        if (fontUiBold_) ImGui::PushFont(fontUiBold_);
        ImGui::TextWrapped("%s", best->label.c_str());
        if (fontUiBold_) ImGui::PopFont();
        ImGui::TextDisabled("%s  |  %s  |  %s", best->category.c_str(), best->region.c_str(),
                            wavelengthLabel(radio_.vfoHz()).c_str());
        if (hit.onAirNow()) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.55f, 1.0f), "ON AIR NOW");
        }
        std::string explain = hit.explanation();
        if (!explainerExpanded_ && explain.size() > 168) explain = explain.substr(0, 165) + "...";
        ImGui::TextWrapped("%s", explain.c_str());
        if (ImGui::Button("Apply Mode")) applyRecommended(*best);
        ImGui::SameLine();
        if (ImGui::Button("Label / Edit")) openLabelEditor(radio_.vfoHz());
        ImGui::SameLine();
        if (ImGui::SmallButton(explainerExpanded_ ? "Less" : "More")) explainerExpanded_ = !explainerExpanded_;
        if (!best->recommendedMode.empty()) {
            ImGui::SameLine();
            ImGui::TextDisabled("%s %.0f Hz%s%s", best->recommendedMode.c_str(), best->recommendedBandwidthHz,
                                best->recommendedDecoder.empty() ? "" : "  ",
                                best->recommendedDecoder.c_str());
        }
        if (explainerExpanded_) {
            int shown = 0;
            for (const auto& m : hit.matches) {
                if (shown++ >= 6) break;
                ImGui::BulletText("%s  [%s]  %s%s", m.label.c_str(), freqLayerName(m.layer).c_str(), m.category.c_str(),
                                  m.onAirNow ? "  ON AIR NOW" : "");
            }
        }
    } else {
        ImGui::TextWrapped("No database match yet. Label this frequency to remember what you heard.");
        if (ImGui::Button("Label / Edit")) openLabelEditor(radio_.vfoHz());
    }
    drawLabelPopup();
}

void MainWindow::drawFreqBrowser() {
    auto status = radio_.freqDb().eibiStatus();
    if (ImGui::Button("Sync EiBi Online")) radio_.freqDb().startEibiSync();
    ImGui::SameLine();
    if (ImGui::Button("Add Custom Label")) openLabelEditor(radio_.vfoHz());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(220);
    if (freqImportPath_[0] == 0) {
        std::snprintf(freqImportPath_, sizeof(freqImportPath_), "%s",
                      (radio_.freqDb().userDir() / "import.csv").string().c_str());
    }
    ImGui::InputText("##import", freqImportPath_, sizeof(freqImportPath_));
    ImGui::SameLine();
    if (ImGui::Button("Import CSV/JSON")) {
        const auto result = radio_.freqDb().importFile(freqImportPath_);
        importStatus_ = result.message;
    }
    ImGui::TextWrapped("%s", status.message.c_str());
    if (!importStatus_.empty()) ImGui::TextWrapped("%s", importStatus_.c_str());

    ImGui::SetNextItemWidth(180);
    ImGui::InputText("Search", freqQuery_, sizeof(freqQuery_));
    ImGui::SameLine();
    ImGui::Checkbox("On Air Now only", &freqOnAirOnly_);
    const char* cats[] = {"All",     "Aviation", "Marine", "Amateur", "Broadcast", "Satellite", "Weather",
                          "Time Signal", "Utility", "ISM / IoT", "Pager", "Navigation", "Astronomy"};
    for (int i = 0; i < 13; ++i) {
        if (i) ImGui::SameLine();
        ImGui::PushID(i);
        const bool on = freqCategory_ == cats[i];
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.48f, 0.66f, 1));
        if (ImGui::SmallButton(cats[i])) freqCategory_ = cats[i];
        if (on) ImGui::PopStyleColor();
        ImGui::PopID();
    }
    const char* layers[] = {"All", "User", "Spot", "Imported", "EiBi", "Allocation"};
    ImGui::SetNextItemWidth(140);
    int layerIdx = 0;
    for (int i = 0; i < 6; ++i) if (freqLayer_ == layers[i]) layerIdx = i;
    if (ImGui::Combo("Layer", &layerIdx, layers, 6)) freqLayer_ = layers[layerIdx];

    auto rows = radio_.freqDb().browserRows(radio_.region(), freqOnAirOnly_);
    const std::string q = freqQuery_;
    std::string ql = q;
    for (char& c : ql) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::vector<FreqEntry> shown;
    for (auto& e : rows) {
        if (freqCategory_ != "All" && e.category != freqCategory_) continue;
        if (freqLayer_ != "All" && freqLayerName(e.layer) != freqLayer_) continue;
        if (!ql.empty()) {
            std::string blob = e.label + " " + e.category + " " + e.region + " " + e.description + " " + e.notes;
            for (char& c : blob) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            char freq[32];
            std::snprintf(freq, sizeof(freq), "%.4f", e.frequencyHz / 1e6);
            if (blob.find(ql) == std::string::npos && std::string(freq).find(ql) == std::string::npos) continue;
        }
        shown.push_back(std::move(e));
    }
    std::sort(shown.begin(), shown.end(), [](const FreqEntry& a, const FreqEntry& b) {
        if (a.frequencyHz != b.frequencyHz) return a.frequencyHz < b.frequencyHz;
        return a.label < b.label;
    });
    if (shown.size() > 400) shown.resize(400);
    ImGui::SameLine();
    ImGui::Text("%d entries", static_cast<int>(shown.size()));
    if (ImGui::BeginTable("freqdb", 7, ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable)) {
        ImGui::TableSetupColumn("Frequency");
        ImGui::TableSetupColumn("Label");
        ImGui::TableSetupColumn("Category");
        ImGui::TableSetupColumn("Region");
        ImGui::TableSetupColumn("Layer");
        ImGui::TableSetupColumn("Explanation");
        ImGui::TableSetupColumn("Actions");
        ImGui::TableHeadersRow();
        for (int i = 0; i < static_cast<int>(shown.size()); ++i) {
            const auto& e = shown[static_cast<size_t>(i)];
            ImGui::PushID(i);
            ImGui::PushID(e.id.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (e.range) ImGui::Text("%.3f-%.3f", e.startHz / 1e6, e.endHz / 1e6);
            else ImGui::Text("%.4f", e.frequencyHz / 1e6);
            if (e.onAirNow) {
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.45f, 0.90f, 0.55f, 1), "ON AIR");
            }
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e.label.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e.category.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(e.region.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(freqLayerName(e.layer).c_str());
            ImGui::TableNextColumn();
            std::string preview = e.description;
            if (preview.size() > 90) preview = preview.substr(0, 90) + "...";
            ImGui::TextUnformatted(preview.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", e.description.c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton("Tune")) {
                const double hz = e.range ? 0.5 * (e.startHz + e.endHz) : e.frequencyHz;
                const DemodMode mode = e.recommendedMode.empty() ? radio_.demod().mode
                                                                : demodModeFromName(e.recommendedMode);
                listenToFrequency(hz, mode, e.recommendedBandwidthHz);
                applyRecommended(e);
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Edit Label")) {
                openLabelEditor(e.range ? 0.5 * (e.startHz + e.endHz) : e.frequencyHz, e.layer == FreqLayer::User ? e.id : "");
            }
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    drawLabelPopup();
}

}  // namespace nesdr
