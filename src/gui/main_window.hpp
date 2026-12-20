#pragma once

#include "app/radio_engine.hpp"
#include "audio/audio_engine.hpp"
#include "gui/spectrum_view.hpp"
#include "util/session_settings.hpp"

#include <string>

struct GLFWwindow;
struct ImFont;

namespace nesdr {

class MainWindow {
public:
    MainWindow();
    ~MainWindow();

    bool init();
    void run();
    void setDemoV3(bool on) { demoV3_ = on; }
    void setDemoV4(bool on) { demoV4_ = on; }

private:
    void frame();
    void drawCockpit();
    void drawVfo();
    void drawSmeter(float signalDb, bool open);
    void drawSpectrum();
    void drawSidebar();
    void drawBasic();
    void drawAdvanced();
    void drawDrawer();
    void drawStatus();
    void drawScanBar();
    void drawExplainer();
    void drawFreqBrowser();
    void drawLabelPopup();
    void openLabelEditor(double hz, const std::string& existingId = {});
    void applyRecommended(const struct FreqEntry& entry);
    void tickDemo();
    void persist();
    void saveBookmark();
    void tuneBookmark(const Bookmark& b);
    void applyRegion(Region r);
    double stepHz() const;
    void loadFonts();
    std::string fontPath(const char* name) const;

    GLFWwindow* window_ = nullptr;
    RadioEngine radio_;
    AudioEngine audio_;
    SpectrumView spectrumView_;
    SpectrumViewState view_{};
    SessionSettings session_{};

    ImFont* fontUi_ = nullptr;
    ImFont* fontUiBold_ = nullptr;
    ImFont* fontMono_ = nullptr;
    ImFont* fontVfo_ = nullptr;

    int sidebarTab_ = 0;
    bool sidebarPicked_ = false;
    bool drawerOpen_ = true;
    int drawerTab_ = 1;
    bool drawerPicked_ = false;
    float drawerHeight_ = 220.0f;
    float sidebarWidth_ = 430.0f;
    int bandIndex_ = 0;
    int audioDevice_ = -1;
    int rtlIndex_ = 0;
    int sourceIndex_ = 0;
    int paletteIndex_ = 0;
    char bookmarkQuery_[64] = {};
    char bookmarkGroup_[48] = {};
    char recPath_[512] = {};
    char iqPath_[512] = {};
    char scanStart_[32] = "88.0";
    char scanEnd_[32] = "108.0";
    char scanStep_[32] = "100";
    float playerSeek_ = 0.0f;
    bool vfoEditing_ = false;
    char vfoEdit_[32] = {};
    double saveAccum_ = 0.0;
    std::string statusLine_;
    bool demoV3_ = false;
    int demoStage_ = 0;
    int drawerForce_ = -1;
    double demoStarted_ = 0.0;
    char scanQuery_[64] = {};
    char msgQuery_[64] = {};
    int scanView_ = 0;  // 0 current, 1 master, 2 past
    int scanSort_ = 0;
    int scanSession_ = 0;
    std::string scanCategory_ = "All";
    std::string msgProtocol_ = "All";
    bool demoV4_ = false;
    bool dbLabelsOn_ = true;
    bool explainerExpanded_ = false;
    bool labelPopupOpen_ = false;
    char labelName_[96] = {};
    char labelCategory_[48] = {};
    char labelNotes_[160] = {};
    char labelExplain_[512] = {};
    char labelId_[64] = {};
    double labelHz_ = 0.0;
    char freqQuery_[64] = {};
    char freqImportPath_[512] = {};
    std::string freqCategory_ = "All";
    std::string freqLayer_ = "All";
    bool freqOnAirOnly_ = false;
    int scanSelected_ = -1;
    std::string importStatus_;
};

}  // namespace nesdr
