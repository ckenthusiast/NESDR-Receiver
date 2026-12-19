#pragma once

#include "app/radio_engine.hpp"
#include "audio/audio_engine.hpp"
#include "gui/spectrum_view.hpp"

#include <string>

struct GLFWwindow;

namespace nesdr {

class MainWindow {
public:
    MainWindow();
    ~MainWindow();

    bool init();
    void run();

private:
    void frame();
    void drawMenu();
    void drawToolbar();
    void drawSpectrum();
    void drawSidePanel();
    void drawStatus();
    void drawTuningTab();
    void drawDemodTab();
    void drawHardwareTab();
    void drawScannerTab();
    void drawRecordingTab();
    void drawBookmarksTab();
    void applyTuneStep(int direction);
    double currentStepHz() const;

    GLFWwindow* window_ = nullptr;
    RadioEngine radio_;
    AudioEngine audio_;
    SpectrumView spectrumView_;
    SpectrumViewState view_{};
    SpectrumConfig specCfg_{};

    char freqBuf_[64] = "100.200000";
    int freqUnit_ = 2;  // 0 Hz, 1 kHz, 2 MHz
    int stepIndex_ = 3;
    int audioDevice_ = -1;
    int rtlIndex_ = 0;
    int sourceIndex_ = 0;
    std::string iqPath_;
    std::string bookmarkQuery_;
    std::string bookmarkTag_;
    Bookmark editBookmark_{};
    bool editingBookmark_ = false;
    char editName_[64] = {};
    char editNotes_[128] = {};
    char editTags_[64] = {};
    char iqBuf_[512] = {};
    float playerSeek_ = 0.0f;
    float iqSeek_ = 0.0f;
    int iqFormatIndex_ = 0;
    std::string statusLine_;
};

}  // namespace nesdr
