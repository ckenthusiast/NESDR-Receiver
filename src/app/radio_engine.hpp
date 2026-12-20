#pragma once

#include "bookmarks/bookmark_store.hpp"
#include "decode/decoder_hub.hpp"
#include "freqdb/freq_db.hpp"
#include "dsp/cleanup.hpp"
#include "dsp/demodulator.hpp"
#include "scanner/band_sweep.hpp"
#include "scanner/scan_history.hpp"
#include "dsp/rds.hpp"
#include "dsp/spectrum.hpp"
#include "radio/band_plan.hpp"
#include "record/audio_player.hpp"
#include "record/audio_recorder.hpp"
#include "record/iq_recorder.hpp"
#include "scanner/autotune.hpp"
#include "scanner/scanner.hpp"
#include "scanner/seek_scan.hpp"
#include "scanner/snr_detect.hpp"
#include "util/session_settings.hpp"
#include "sdr/device_manager.hpp"
#include "sdr/iq_file_source.hpp"
#include "sdr/rtl_sdr_source.hpp"
#include "sdr/simulated_source.hpp"
#include "util/ring_buffer.hpp"
#include "util/types.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nesdr {

struct RadioStatus {
    bool running = false;
    SourceKind source = SourceKind::Simulated;
    std::string sourceName;
    double centerHz = 100.0e6;
    double vfoHz = 100.2e6;
    double sampleRate = 2.4e6;
    float signalDb = -120.0f;
    bool squelchOpen = true;
    DemodMode mode = DemodMode::WFM;
    std::string message;
};

class RadioEngine {
public:
    RadioEngine();
    ~RadioEngine();

    bool start();
    void stop();
    bool running() const { return running_.load(); }

    void setSourceKind(SourceKind kind, int rtlIndex = 0);
    bool loadIqFile(const std::filesystem::path& path);
    SourceKind sourceKind() const { return sourceKind_; }

    void setVfo(double hz, bool retuneCenter = true);
    double vfoHz() const { return vfoHz_.load(); }
    double centerHz() const { return centerHz_.load(); }
    void setCenter(double hz);
    void setSampleRate(double sps);
    double sampleRate() const { return sampleRate_.load(); }

    void setDemod(const DemodConfig& cfg);
    DemodConfig demod() const;

    void setGainAuto(bool on);
    void setRtlAgc(bool on);
    void setGainDb(float db);
    void setPpm(int ppm);
    void setDirectSampling(DirectSampling mode);
    void setOffsetTuning(bool on);
    bool gainAuto() const { return gainAuto_; }
    bool rtlAgc() const { return rtlAgc_; }
    float gainDb() const { return gainDb_; }
    int ppm() const { return ppm_; }
    DirectSampling directSampling() const { return direct_; }
    bool offsetTuning() const { return offsetTuning_; }
    std::vector<float> gainSteps() const;

    void setSpectrumConfig(const SpectrumConfig& cfg);
    SpectrumConfig spectrumConfig() const;
    SpectrumFrame spectrum() const;

    RadioStatus status() const;
    float signalDb() const { return signalDb_.load(); }
    bool squelchOpen() const { return squelchOpen_.load(); }

    // Audio produced by the DSP thread, consumed by the audio backend.
    size_t pullAudio(float* out, size_t n);

    void setAfc(bool on) { afc_ = on; }
    bool afc() const { return afc_; }
    PeakResult snapToPeak(bool wholeView, double searchHz = 50000.0);

    Scanner& scanner() { return scanner_; }
    void startScanner();
    void stopScanner();
    void tickScanner();

    AudioRecorder& audioRecorder() { return audioRec_; }
    IqRecorder& iqRecorder() { return iqRec_; }
    AudioPlayer& audioPlayer() { return audioPlayer_; }
    IqFileSource* iqSource();

    BookmarkStore& bookmarks() { return bookmarks_; }
    DeviceManager& devices() { return devices_; }

    void selectVfoA();
    void selectVfoB();
    bool usingVfoB() const { return vfoB_; }
    void swapVfos();

    std::string lastError() const;

    bool autoConnect();
    bool hardwareConnected() const { return hardwareConnected_; }

    // Called from the UI thread. Recovers an unplugged dongle immediately and
    // checks for a newly plugged RTL-SDR about every 2 seconds.
    enum class HotplugAction { None, Connected, Disconnected };
    HotplugAction pollHotplug();
    void noteManualSource(SourceKind kind);
    bool preferSimulated() const { return preferSimulated_; }
    void setPreferSimulated(bool on) { preferSimulated_ = on; }
    // Test hook: pretend the streaming dongle reported a USB disconnect.
    void notifyRtlLost() { rtlLost_ = true; }
    HotplugAction fallbackFromRtl(const std::string& message);

    void setRegion(Region r);
    Region region() const { return region_; }
    void applyBand(const BandPlan& band);
    const std::string& activeBandId() const { return bandId_; }

    void setSeekSnrDb(float db) { seekSnrDb_ = db; }
    float seekSnrDb() const { return seekSnrDb_; }
    void startSeek(int direction);
    void startBandScan();
    void stopSeekScan();
    void tickSeekScan();
    bool seeking() const { return seekActive_; }
    bool bandScanning() const { return scanActive_; }
    std::vector<ScanHit> scanResults() const;
    float noiseFloorDb() const { return noiseFloorDb_.load(); }

    void addLockout(double hz);
    void removeLockout(double hz);
    void clearLockouts();
    const std::vector<double>& lockouts() const { return lockouts_; }
    void setLockouts(std::vector<double> v) { lockouts_ = std::move(v); }

    std::string rdsPs() const;
    std::string rdsRadioText() const;
    bool rdsSynced() const { return rdsSynced_.load(); }

    void setRecordingsPath(std::filesystem::path p);
    std::filesystem::path recordingsPath() const { return recordingsPath_; }
    bool startAudioRecording();
    bool startIqRecording(IqFormat format = IqFormat::CF32);
    std::string stationLabel() const;

    SessionSettings captureSettings() const;
    void applySettings(const SessionSettings& s);

    void setClean(const CleanConfig& cfg);
    CleanConfig clean() const { return cleanCfg_; }
    CleanStatus cleanStatus() const;
    void setDecoderToggles(const DecoderToggles& t);
    DecoderToggles decoderToggles() const { return hub_.toggles(); }
    std::vector<DecodedMessage> decodedMessages() const { return hub_.messages(); }
    void clearDecodedMessages() { hub_.clear(); }
    void retainLatestDecodedMessages() { hub_.retainLatestPerProtocol(); }

    void startAllBandScan();
    void startFullSpectrumScan();
    void startDigitalHunt();
    void startDemoAutomation();
    void pauseAutomation();
    void resumeAutomation();
    void stopAutomation();
    void tickAutomation();
    void setContinuousWatch(bool on) { continuousWatch_ = on; }
    bool continuousWatch() const { return continuousWatch_; }
    bool automationActive() const { return autoActive_; }
    bool automationPaused() const { return autoPaused_; }
    std::string automationBand() const { return autoBand_; }
    std::string automationKind() const { return autoKind_; }
    float automationProgress() const { return autoProgress_; }
    int automationHits() const { return autoHits_; }
    std::string automationWavelength() const;

    ScanHistoryStore& scanHistory() { return history_; }
    std::vector<ScanSignal> currentScanSignals() const;
    void tuneSignal(const ScanSignal& s);

    FrequencyDatabase& freqDb() { return freqDb_; }
    const FrequencyDatabase& freqDb() const { return freqDb_; }
    void seedDemoScanHistory();

    // DAB Mode I capture. The worker stops spectrum/demod and feeds IQ to DabEngine.
    bool beginDabCapture(double centerHz);
    void endDabCapture();
    void setDabCenter(double hz);
    bool dabCaptureActive() const { return dabCapture_.load(); }
    size_t readDabIq(Complex* out, size_t n);
    size_t dabIqAvailable() const;

    // Analogue TV capture shares the IQ ring. Normal demod stays paused unless
    // the caller leaves capture to listen to a sound carrier separately.
    bool beginTvCapture(double centerHz, double sampleRate = 2400000.0);
    void endTvCapture();
    void setTvCenter(double hz);
    bool tvCaptureActive() const { return tvCapture_.load(); }
    size_t readTvIq(Complex* out, size_t n);

    void setHotplugPaused(bool paused) { hotplugPaused_ = paused; }
    bool hotplugPaused() const { return hotplugPaused_; }
    // Release the RTL-SDR USB handle so the DVB kernel driver can bind.
    void releaseHardware();

private:
    void worker();
    void applyHardware();
    void maybeRetuneCenter();
    ISdrSource* source();
    std::vector<SpectrumPeak> currentPeaks() const;
    void finishScan();

    std::unique_ptr<SimulatedSource> sim_;
    std::unique_ptr<RtlSdrSource> rtl_;
    std::unique_ptr<IqFileSource> iq_;
    SourceKind sourceKind_ = SourceKind::Simulated;
    int rtlIndex_ = 0;

    Demodulator demod_;
    SpectrumAnalyzer spectrum_;
    SpectrumConfig specCfg_{};
    DemodConfig demodCfg_{};

    std::atomic<bool> running_{false};
    std::atomic<double> vfoHz_{100.2e6};
    std::atomic<double> centerHz_{100.0e6};
    std::atomic<double> sampleRate_{2.4e6};
    std::atomic<float> signalDb_{-120.0f};
    std::atomic<bool> squelchOpen_{true};
    std::atomic<bool> afc_{false};

    double vfoA_ = 100.2e6;
    double vfoBFreq_ = 99.5e6;
    bool vfoB_ = false;

    bool gainAuto_ = true;
    bool rtlAgc_ = false;
    float gainDb_ = 29.7f;
    int ppm_ = 0;
    DirectSampling direct_ = DirectSampling::Disabled;
    bool offsetTuning_ = false;

    RingBuffer<float> audioBuf_{48000 * 2};
    std::thread worker_;
    mutable std::mutex mu_;
    std::string lastError_;

    Scanner scanner_;
    AudioRecorder audioRec_;
    IqRecorder iqRec_;
    AudioPlayer audioPlayer_;
    BookmarkStore bookmarks_;
    DeviceManager devices_;

    Region region_ = Region::UkEu;
    std::string bandId_ = "eu-fm";
    float seekSnrDb_ = 10.0f;
    std::vector<double> lockouts_;
    std::filesystem::path recordingsPath_;
    bool hardwareConnected_ = false;
    bool preferSimulated_ = false;
    std::atomic<bool> rtlLost_{false};
    std::chrono::steady_clock::time_point lastHotplug_{};

    RdsDecoder rds_;
    mutable std::mutex rdsMu_;
    std::string rdsPs_;
    std::string rdsText_;
    std::atomic<bool> rdsSynced_{false};

    std::atomic<float> noiseFloorDb_{-120.0f};
    bool seekActive_ = false;
    bool scanActive_ = false;
    int seekDir_ = 1;
    double seekOriginHz_ = 0.0;
    int settleLeft_ = 0;
    double scanCursorHz_ = 0.0;
    std::vector<ScanHit> scanHits_;
    mutable std::mutex scanMu_;

    DecoderHub hub_;
    CleanConfig cleanCfg_{};
    ScanHistoryStore history_;
    ScanSession session_;
    mutable std::mutex histMu_;
    FrequencyDatabase freqDb_;

    bool autoActive_ = false;
    bool autoPaused_ = false;
    bool continuousWatch_ = false;
    bool demoChain_ = false;
    std::string autoKind_;
    std::string autoBand_;
    float autoProgress_ = 0.0f;
    int autoHits_ = 0;
    std::vector<SweepBand> autoBands_;
    std::vector<HuntTarget> hunt_;
    size_t autoIndex_ = 0;
    double autoCursorHz_ = 0.0;
    int autoPhase_ = 0;  // 0 settle, 1 dwell
    double autoWaitUntil_ = 0.0;
    std::vector<ScanSignal> dwellQueue_;
    size_t dwellIndex_ = 0;
    std::atomic<float> clipFraction_{0.0f};
    double lastCleanAdjust_ = 0.0;

    std::atomic<bool> dabCapture_{false};
    std::atomic<bool> tvCapture_{false};
    bool hotplugPaused_ = false;
    RingBuffer<Complex> dabRing_{1048576};
    mutable std::mutex dabMu_;
    bool dabSaved_ = false;
    double dabPrevRate_ = 2.4e6;
    double dabPrevCenter_ = 100.0e6;
    double dabPrevVfo_ = 100.2e6;
    DemodConfig dabPrevDemod_{};
    DirectSampling dabPrevDirect_ = DirectSampling::Disabled;

    void beginAutomation(const std::string& kind);
    void applySweepBand(const SweepBand& band, double cursorHz);
    void finishAutomation();
    void recordDwell(const ScanSignal& seed);
    double nowSec() const;
};

}  // namespace nesdr
