#pragma once

#include "app/radio_engine.hpp"
#include "audio/audio_engine.hpp"
#include "civilian/civilian_db.hpp"
#include "dab/dab_engine.hpp"
#include "explorer/rf_explorer_engine.hpp"
#include "gui/spectrum_view.hpp"
#include "gui/workspace.hpp"
#include "tv/analog_tv.hpp"
#include "tv/driver_manager.hpp"
#include "tv/dvbt_engine.hpp"
#include "tv/quick_list.hpp"
#include "tv/tv_play_retry.hpp"
#include "util/session_settings.hpp"

#include <string>
#include <unordered_set>
#include <vector>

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
    void setDemoV5(bool on) { demoV5_ = on; }
    void setDemoV6(bool on) { demoV6_ = on; }

private:
    void frame();
    void tick();
    void drawCockpit();
    void drawVfo();
    void drawSmeter(float signalDb, bool open);
    void drawSpectrum();
    void drawRibbon();
    void drawWorkspace();
    void drawFmWorkspace();
    void drawAmWorkspace();
    void drawSwWorkspace();
    void drawVhfWorkspace();
    void drawUhfWorkspace();
    void drawHamWorkspace();
    void drawCbWorkspace();
    void drawDabWorkspace();
    void drawTvWorkspace();
    void drawRfScannerWorkspace();
    void drawDatabaseWorkspace();
    void drawRecordingsWorkspace();
    void drawStatusWorkspace();
    void drawBroadcastControls(bool showSeek, bool showScan, const char* scanLabel);
    void drawStationList(const char* id, const char* bandFilter);
    void drawSignalBar(float signalDb);
    void drawSidebar();
    void drawBasic();
    void drawAdvanced();
    void drawDabTab();
    void drawCivilianTab();
    void drawTvTab();
    void drawExplorerTab();
    void drawExplorerOverview();
    void drawExplorerInspector();
    void setWorkspace(Workspace workspace);
    void setMainTab(int tab);
    void applyWorkspaceTuning(Workspace workspace);
    void listenToFrequency(double hz, DemodMode mode, float bandwidthHz);
    void tuneHamFrequency(double hz, DemodMode mode, float bandwidthHz);
    void tuneCbChannel(int channel, bool keepMode);
    void rememberCbDemod();
    void tickCbScan();
    void toggleTvFullscreen();
    void toggleStationFavourite(const std::string& name, double hz, DemodMode mode, float bandwidthHz,
                                const std::string& group);
    void noteDiagnostic(const std::string& line);
    bool ribbonButton(const char* label, Workspace workspace, int dotKind);
    bool sharedMuted() const;
    void setSharedMute(bool muted);
    void enterDabTab();
    void leaveDabTab();
    void enterTvTab();
    void leaveTvTab();
    void enterDvbtMode();
    void leaveDvbtMode();
    void enterAnalogMode();
    void tickTv();
    void requestTvChannel(const std::string& channel);
    void retryPendingTvChannel();
    void finishSdrSwitch();
    void requestSdrDriver();
    void requestDvbDriver();
    void drawDriverNotice();
    void drawQuickList();
    void logQuickListFinds();
    void activateQuickEntry(const QuickEntry& entry);
    void applyPendingQuickTune();
    bool sdrDriverHeld() const;
    bool watchingDvbt() const;
    bool explorerOwnsDongle() const;
    void syncExplorerCatalog();
    void releaseDongleForExplorer();
    void startExplorerScan();
    void tuneExplorerSignal(const RfExplorerSignal& signal);
    void applyExplorerTune();
    size_t pullOutputAudio(float* out, size_t n);
    void uploadTvTexture(const std::vector<uint8_t>& rgb, int width, int height, unsigned& texture, int& texW,
                         int& texH);
    void tuneCivilian(const CivilianStation& station);
    void refreshCivilianFilter();
    void uploadMotTexture(const DabStatus& status);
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
    DabEngine dab_;
    DvbtEngine dvbt_;
    AnalogTvEngine analog_;
    DriverManager drivers_;
    QuickList quickList_;
    RfExplorerEngine explorer_;
    CivilianRadioDb civilian_;
    AudioEngine audio_;
    SpectrumView spectrumView_;
    SpectrumViewState view_{};
    SessionSettings session_{};

    ImFont* fontUi_ = nullptr;
    ImFont* fontUiBold_ = nullptr;
    ImFont* fontMono_ = nullptr;
    ImFont* fontVfo_ = nullptr;

    Workspace workspace_ = Workspace::Fm;
    int sidebarTab_ = 0;  // Kept in sync with workspace_ for older call sites.
    int rfScannerMode_ = 0;  // 0 live VFO, 1 overnight sweep
    int databaseTab_ = 0;
    int amBand_ = 0;  // 0 MW, 1 LW
    int amStepKhz_ = 9;
    int swStepHz_ = 1000;
    bool tvFullscreen_ = false;
    bool swWaterfall_ = false;
    bool tvTheater_ = false;
    bool tvSession_ = false;
    char stationQuery_[64] = {};
    char dabQuery_[64] = {};
    char dabEnsemble_[48] = {};
    char tvQuery_[64] = {};
    char recordingQuery_[64] = {};
    std::string selectedRecording_;
    bool wavDownloadOpen_ = false;
    std::string wavDownloadSource_;
    char wavDownloadDest_[512] = {};
    std::string wavDownloadStatus_;
    std::vector<std::string> diagnosticLog_;
    double swHz_ = 9.650e6;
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
    bool demoV5_ = false;
    char civQuery_[96] = {};
    char civImportPath_[512] = {};
    std::string civCountry_ = "All";
    std::string civBand_ = "All";
    bool civNearMe_ = false;
    int civCity_ = 0;
    float civLat_ = 51.5074f;
    float civLon_ = -0.1278f;
    float civRadiusKm_ = 80.0f;
    std::vector<int> civRows_;
    std::string civFilterKey_;
    std::string civStatus_;
    unsigned motTexture_ = 0;
    int motTexW_ = 0;
    int motTexH_ = 0;
    size_t motBytesSeen_ = 0;
    bool dabTabEntered_ = false;
    bool demoV6_ = false;
    int tvMode_ = 0;  // 0 DVB-T, 1 Analogue TV
    bool tvTabEntered_ = false;
    bool dvbtSwitchPending_ = false;
    TvPlayRetry pendingTvChannel_;
    bool sdrSwitchPending_ = false;
    int quickFilter_ = 0;  // 0 all, 1 DAB, 2 TV
    bool quickTunePending_ = false;
    QuickEntry pendingQuick_{};
    std::unordered_set<std::string> quickLogged_;
    bool dabScanLogged_ = false;
    bool dvbtScanLogged_ = false;
    bool analogScanLogged_ = false;
    unsigned tvTexture_ = 0;
    int tvTexW_ = 0;
    int tvTexH_ = 0;
    unsigned analogTexture_ = 0;
    int analogTexW_ = 0;
    int analogTexH_ = 0;
    int explorerPreset_ = 0;
    char explorerStartMhz_[32] = "24.0";
    char explorerEndMhz_[32] = "1766.0";
    float explorerSnr_ = 10.0f;
    int explorerFft_ = 4096;
    int explorerDwell_ = 16;
    float explorerOverlap_ = 0.75f;
    bool explorerContinuous_ = true;
    char explorerQuery_[64] = {};
    float explorerMinSnr_ = 0.0f;
    int explorerMinHits_ = 0;
    float explorerMinBw_ = 0.0f;
    int explorerSort_ = 0;
    bool explorerSortDesc_ = false;
    int explorerList_ = 0;
    std::string explorerSelected_;
    std::string explorerEditId_;
    char explorerName_[96] = {};
    char explorerNotes_[160] = {};
    char explorerSessionNotes_[256] = {};
    bool explorerNotesLoaded_ = false;
    bool explorerClearConfirm_ = false;
    bool explorerStartPending_ = false;
    bool explorerTunePending_ = false;
    RfExplorerSignal pendingExplorerTune_{};
    std::string explorerExportStatus_;
    std::string rfScanStatus_;
    double vhfHz_ = 145.500e6;
    double uhfHz_ = 446.00625e6;
    int vhfPreset_ = 1;
    int uhfPreset_ = 3;
    double hamHz_ = 14.200e6;
    int hamBand_ = 5;
    int hamStepHz_ = 100;
    int hamListTab_ = 0;
    char hamQuery_[64] = {};
    double cbHz_ = 27.185e6;
    int cbChannel_ = 19;
    int cbPlan_ = 0;
    DemodMode cbMode_ = DemodMode::NFM;
    float cbBandwidthHz_ = 10000.0f;
    bool cbScanning_ = false;
    double cbScanHoldUntil_ = 0.0;
    std::string cbScanStatus_;
};

}  // namespace nesdr
