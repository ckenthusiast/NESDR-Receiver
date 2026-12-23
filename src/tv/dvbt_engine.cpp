#include "tv/dvbt_engine.hpp"
#include "tv/mpeg_ts.hpp"

#include "tv/dvb_paths.hpp"
#include "tv/quick_list.hpp"
#include "util/paths.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <system_error>
#ifndef _WIN32
#include <csignal>
#endif
#include <ctime>
#include <deque>
#include <filesystem>
#include <iterator>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "tv/rtl2832u_usb_dvbt.hpp"
#include "tv/win_bda_tuner.hpp"
#endif

#ifdef __linux__
#include "tv/rtl2832u_usb_dvbt.hpp"
#include <fcntl.h>
#include <linux/dvb/dmx.h>
#include <linux/dvb/frontend.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace nesdr {
namespace {

const std::vector<DvbtRfChannel>& buildTable() {
    static std::vector<DvbtRfChannel> table;
    if (!table.empty()) return table;
    for (int ch = 5; ch <= 12; ++ch) {
        DvbtRfChannel c;
        c.channel = ch;
        c.centerHz = 177.5e6 + static_cast<double>(ch - 5) * 7.0e6;
        c.bandwidthHz = 7000000;
        c.vhf = true;
        table.push_back(c);
    }
    for (int ch = 21; ch <= 60; ++ch) {
        DvbtRfChannel c;
        c.channel = ch;
        c.centerHz = 306000000.0 + static_cast<double>(ch) * 8000000.0;
        c.bandwidthHz = 8000000;
        c.vhf = false;
        table.push_back(c);
    }
    return table;
}

bool isRetiredSimulatedName(const std::string& name) {
    return name == "PSB1 BBC A" || name == "PSB2 D3&4" || name == "COM4 SDN";
}

}  // namespace

const std::vector<DvbtRfChannel>& dvbtChannelTable() { return buildTable(); }

const DvbtRfChannel* findDvbtChannel(int channel) {
    for (const auto& ch : dvbtChannelTable()) {
        if (ch.channel == channel) return &ch;
    }
    return nullptr;
}

DvbtEngine::DvbtEngine() {
#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    storePath_ = configDir() / "dvbt_channels.json";
    frame_.assign(static_cast<size_t>(frameW_ * frameH_ * 3), 0);
#ifdef _WIN32
    usbTuner_ = std::make_unique<Rtl2832uUsbDvbt>();
    winTuner_ = std::make_unique<WinBdaTuner>();
#elif defined(__linux__)
    usbTuner_ = std::make_unique<Rtl2832uUsbDvbt>();
#endif
}

DvbtEngine::~DvbtEngine() { leave(); }

void DvbtEngine::setStorePath(std::filesystem::path path) { storePath_ = std::move(path); }

bool DvbtEngine::frontendReady() const {
#if defined(__linux__) || defined(_WIN32)
    return dvbtFrontendPresent();
#else
    return false;
#endif
}

bool DvbtEngine::enter() {
    if (active_.load()) return true;
    loadChannels();
    if (services().empty()) seedFromQuickList(storePath_.parent_path() / "quick_list.json");
    const bool ready = frontendReady();
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_ = {};
        status_.active = true;
        status_.frontendReady = ready;
        status_.message = ready ? "DVB-T frontend ready" : "Connect NESDR SMArt v5 to receive DVB-T";
    }
    active_ = true;
    return true;
}

void DvbtEngine::leave() {
    stopScan();
    stopPlayback();
    stopPopOut();
    closeHardware();
    active_ = false;
    std::lock_guard<std::mutex> lock(mu_);
    status_.active = false;
    status_.playing = false;
    status_.scanning = false;
}

void DvbtEngine::startScan(bool includeVhf) {
    if (!active_.load() && !enter()) return;
    if (scanning_.load()) return;
    if (!frontendReady()) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.message = "Connect NESDR SMArt v5 to receive DVB-T";
        status_.scanning = false;
        return;
    }
    stopPlayback();
    // stopPlayback() leaves playStop_ set. A scan must not inherit that flag,
    // or every mux lock wait returns immediately with no lock.
    playStop_ = false;
    scanning_ = true;
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_.scanning = true;
        status_.scanProgress = 0.0f;
        status_.message = includeVhf ? "Scanning VHF and UHF" : "Scanning UK Freeview SD (Ch 21–60)";
    }
    if (scanThread_.joinable()) scanThread_.join();
    scanThread_ = std::thread([this, includeVhf] { scanLoop(includeVhf); });
}

bool DvbtEngine::lockWaitCancelled(bool forScan) const {
    if (forScan) return !scanning_.load();
    return playStop_.load();
}

void DvbtEngine::armScanFlagsForTest() {
    stopPlayback();
    playStop_ = false;
    scanning_ = true;
}

void DvbtEngine::stopScan() {
    scanning_ = false;
    if (scanThread_.joinable()) scanThread_.join();
    std::lock_guard<std::mutex> lock(mu_);
    status_.scanning = false;
}

void DvbtEngine::tick() {
    if (!active_.load()) return;
    reapPopOut();
    DvbtStatus snap;
    if (readHardwareStats(snap)) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.locked = snap.locked;
        status_.hasSignal = snap.hasSignal;
        status_.hasCarrier = snap.hasCarrier;
        status_.hasViterbi = snap.hasViterbi;
        status_.hasSync = snap.hasSync;
        status_.hasLock = snap.hasLock;
        status_.signalDb = snap.signalDb;
        status_.snrDb = snap.snrDb;
        status_.ber = snap.ber;
        status_.uncorrected = snap.uncorrected;
        status_.frontendReady = true;
    }
}

bool DvbtEngine::play(const std::string& name) {
    DvbtService chosen;
    {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto& svc : services_) {
            if (svc.name == name) chosen = svc;
        }
    }
    if (chosen.name.empty()) return false;
    if (!frontendReady()) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.message = "Connect NESDR SMArt v5 to receive DVB-T";
        return false;
    }
    stopPlayback();
    playing_ = true;
    playStop_ = false;
#ifdef __linux__
    {
        // A new channel starts with no picture: the previous channel's frame must
        // not stay on screen while the new channel's audio plays, and if the new
        // channel's video cannot be decoded the old picture must not remain.
        std::lock_guard<std::mutex> lock(mu_);
        frame_.assign(static_cast<size_t>(frameW_) * static_cast<size_t>(frameH_) * 3u, 0);
        frameSeq_ = 0;
        frameSeen_ = 0;
        audio_.clear();
    }
#endif
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_.playing = true;
        status_.playingName = chosen.name;
        status_.channel = chosen.channel;
        status_.frequencyHz = chosen.frequencyHz;
        status_.locked = true;
        status_.hasLock = true;
        status_.message = "Playing " + chosen.name;
    }
    playThread_ = std::thread([this] { playbackLoop(); });
    return true;
}

void DvbtEngine::stopPlayback() {
    playStop_ = true;
    playing_ = false;
#ifdef __linux__
    const pid_t pid = ffmpegPid_.load();
    if (pid > 0) kill(pid, SIGTERM);
#elif defined(_WIN32)
    HANDLE proc = static_cast<HANDLE>(winFfmpegProc_.load());
    if (proc) TerminateProcess(proc, 0);
#endif
    if (playThread_.joinable()) playThread_.join();
    pipePlayback_ = false;
    closeHardware();
    std::lock_guard<std::mutex> lock(mu_);
    status_.playing = false;
}

bool DvbtEngine::popOut() {
    std::string name;
    {
        std::lock_guard<std::mutex> lock(mu_);
        name = status_.playingName;
    }
    if (name.empty()) return false;
#ifdef __linux__
    if (!frontendReady() || dvbtDvrPath().empty()) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.message = usingUsbTuner_
            ? "Pop Out is only available with a kernel DVB device"
            : "Pop Out needs a live DVB-T transport stream";
        return false;
    }
    reapPopOut();
    stopPopOut();
    const pid_t pid = fork();
    if (pid < 0) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.message = "Could not start ffplay";
        return false;
    }
    if (pid == 0) {
        std::signal(SIGPIPE, SIG_IGN);
        const std::string dvrPath = dvbtDvrPath();
        const int dvr = dvrPath.empty() ? -1 : ::open(dvrPath.c_str(), O_RDONLY | O_CLOEXEC);
        const int nullFd = ::open("/dev/null", O_RDWR | O_CLOEXEC);
        if (dvr < 0 || nullFd < 0) _exit(127);
        if (dvr != STDIN_FILENO) dup2(dvr, STDIN_FILENO);
        else fcntl(STDIN_FILENO, F_SETFD, 0);
        if (nullFd != STDOUT_FILENO) dup2(nullFd, STDOUT_FILENO);
        else fcntl(STDOUT_FILENO, F_SETFD, 0);
        if (nullFd != STDERR_FILENO) dup2(nullFd, STDERR_FILENO);
        else fcntl(STDERR_FILENO, F_SETFD, 0);
        const long maxFd = sysconf(_SC_OPEN_MAX);
        const int limit = maxFd > 0 && maxFd < 4096 ? static_cast<int>(maxFd) : 4096;
        for (int fd = 3; fd < limit; ++fd) ::close(fd);
        execlp("ffplay", "ffplay", "-hide_banner", "-loglevel", "error", "-f", "mpegts", "-i", "pipe:0", nullptr);
        _exit(127);
    }
    popPid_ = pid;
    return true;
#else
    return false;
#endif
}

bool DvbtEngine::playMpegTsFile(const std::filesystem::path& path, uint16_t serviceId) {
#ifdef __linux__
    stopPlayback();
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    playing_ = true;
    playStop_ = false;
    pipePlayback_ = true;
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_.playing = true;
        status_.playingName = path.filename().string();
        status_.message = "Playing recorded MPEG-TS";
    }
    playThread_ = std::thread([this, fd, serviceId] { decodeLoop(fd, serviceId, true, true); });
    return true;
#elif defined(_WIN32)
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return false;
    stopPlayback();
    playing_ = true;
    playStop_ = false;
    pipePlayback_ = true;
    winPlaybackFile_ = path;
    winPlaybackFileSid_ = serviceId;
    winPlaybackFileAudioOnly_ = false;
    {
        std::ifstream in(path, std::ios::binary);
        MpegTsParser parser;
        std::vector<uint8_t> buf(188 * 256);
        for (int i = 0; i < 64 && in; ++i) {
            in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
            const auto got = in.gcount();
            if (got <= 0) break;
            parser.push(buf.data(), static_cast<size_t>(got));
        }
        for (const auto& svc : parser.services()) {
            if (svc.programNumber == serviceId && svc.videoPid == 0 && svc.audioPid != 0) winPlaybackFileAudioOnly_ = true;
        }
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        status_.playing = true;
        status_.playingName = path.filename().string();
        status_.message = "Playing recorded MPEG-TS";
    }
    playThread_ = std::thread([this] { decodeLoopWin(winPlaybackFileSid_, winPlaybackFileAudioOnly_); });
    return true;
#else
    (void)path;
    (void)serviceId;
    return false;
#endif
}

DvbtStatus DvbtEngine::status() const {
    std::lock_guard<std::mutex> lock(mu_);
    DvbtStatus st = status_;
    st.active = active_.load();
    st.scanning = scanning_.load();
    st.playing = playing_.load();
    st.frontendReady = frontendReady();
    return st;
}

std::vector<DvbtService> DvbtEngine::services() const {
    std::lock_guard<std::mutex> lock(mu_);
    return services_;
}

bool DvbtEngine::copyFrame(std::vector<uint8_t>& rgb, int& width, int& height) {
    std::lock_guard<std::mutex> lock(mu_);
    if (frameSeq_ == 0) return false;
    if (frame_.size() != static_cast<size_t>(frameW_) * static_cast<size_t>(frameH_) * 3u) return false;
    rgb = frame_;
    width = frameW_;
    height = frameH_;
    frameSeen_ = frameSeq_;
    return true;
}

uint64_t DvbtEngine::frameSeq() const {
    std::lock_guard<std::mutex> lock(mu_);
    return frameSeq_;
}

size_t DvbtEngine::pullAudio(float* out, size_t n) {
    const size_t got = audio_.read(out, n);
    if (got < n) std::fill(out + got, out + n, 0.0f);
    const bool mute = mute_.load();
    const float volume = volume_.load();
    for (size_t i = 0; i < n; ++i) out[i] = mute ? 0.0f : out[i] * volume;
    return got;
}

void DvbtEngine::setVolume(float volume, bool mute) {
    volume_ = volume;
    mute_ = mute;
}

bool DvbtEngine::loadChannels() {
    std::ifstream in(storePath_);
    if (!in) return false;
    nlohmann::json j;
    try {
        in >> j;
    } catch (...) {
        return false;
    }
    std::vector<DvbtService> loaded;
    if (!j.contains("channels") || !j["channels"].is_array()) return false;
    for (const auto& item : j["channels"]) {
        DvbtService svc;
        svc.channel = item.value("channel", 0);
        svc.frequencyHz = item.value("frequency_hz", 0.0);
        svc.serviceId = static_cast<uint16_t>(item.value("service_id", 0));
        svc.videoPid = static_cast<uint16_t>(item.value("video_pid", 0));
        svc.audioPid = static_cast<uint16_t>(item.value("audio_pid", 0));
        svc.lcn = item.value("lcn", 0);
        svc.name = item.value("name", "");
        svc.provider = item.value("provider", "");
        svc.multiplex = item.value("multiplex", "");
        if (svc.name.empty()) continue;
        if (isRetiredSimulatedName(svc.provider) || isRetiredSimulatedName(svc.multiplex)) continue;
        loaded.push_back(std::move(svc));
    }
    std::lock_guard<std::mutex> lock(mu_);
    services_ = std::move(loaded);
    return true;
}

bool DvbtEngine::seedFromQuickList(const std::filesystem::path& quickListPath) {
    if (!services().empty()) return false;
    QuickList list;
    list.setPath(quickListPath);
    if (!list.load()) return false;
    std::vector<DvbtService> seeded;
    for (const auto& entry : list.entries()) {
        if (entry.kind != QuickKind::Dvbt || entry.name.empty()) continue;
        DvbtService svc;
        svc.name = entry.name;
        svc.frequencyHz = entry.frequencyHz;
        svc.serviceId = static_cast<uint16_t>(entry.serviceId);
        svc.videoPid = entry.videoPid;
        svc.audioPid = entry.audioPid;
        svc.lcn = entry.lcn;
        svc.multiplex = entry.channel;
        for (const auto& rf : dvbtChannelTable()) {
            if (std::fabs(rf.centerHz - entry.frequencyHz) < 1000.0) {
                svc.channel = rf.channel;
                break;
            }
        }
        if (svc.channel == 0 && entry.channel.rfind("Ch ", 0) == 0) {
            svc.channel = std::atoi(entry.channel.c_str() + 3);
            if (const DvbtRfChannel* rf = findDvbtChannel(svc.channel)) svc.frequencyHz = rf->centerHz;
        }
        if (svc.channel == 0 && svc.frequencyHz <= 0.0) continue;
        seeded.push_back(std::move(svc));
    }
    if (seeded.empty()) return false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        services_ = std::move(seeded);
    }
    return saveChannels();
}

void DvbtEngine::commitScanResults(std::vector<DvbtService> found) {
    if (found.empty()) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.message = services_.empty() ? "Scan finished with no channels" : "Scan finished with no new channels; saved list kept";
        return;
    }
    {
        std::lock_guard<std::mutex> lock(mu_);
        services_ = std::move(found);
    }
    saveChannels();
}

bool DvbtEngine::saveChannels() const {
    nlohmann::json j;
    j["channels"] = nlohmann::json::array();
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto& svc : services_) {
        j["channels"].push_back({{"channel", svc.channel},
                                 {"frequency_hz", svc.frequencyHz},
                                 {"service_id", svc.serviceId},
                                 {"video_pid", svc.videoPid},
                                 {"audio_pid", svc.audioPid},
                                 {"lcn", svc.lcn},
                                 {"name", svc.name},
                                 {"provider", svc.provider},
                                 {"multiplex", svc.multiplex}});
    }
    std::ofstream out(storePath_);
    if (!out) return false;
    out << j.dump(2);
    return true;
}

void DvbtEngine::scanLoop(bool includeVhf) {
#if defined(_WIN32) || defined(__linux__)
    dvbtDiagReset(includeVhf ? "DVB-T Scan (VHF + UHF)" : "DVB-T Scan (UK Freeview SD Ch 21-60)");
#endif
    std::vector<DvbtRfChannel> sweep;
    for (const auto& ch : dvbtChannelTable()) {
        if (!includeVhf && ch.vhf) continue;
        sweep.push_back(ch);
    }
    std::vector<DvbtService> found;
    std::string fatalError;
    for (size_t i = 0; i < sweep.size() && scanning_.load(); ++i) {
        const auto& ch = sweep[i];
        bool tuned = false;
        bool locked = false;
        std::string names;
        {
            std::lock_guard<std::mutex> lock(mu_);
            status_.channel = ch.channel;
            status_.frequencyHz = ch.centerHz;
        }
        std::vector<DvbtService> mux;
        tuned = tuneHardware(ch, true);
#if defined(_WIN32) || defined(__linux__)
        const int siDwellMs = 3500;
#else
        const int siDwellMs = 2500;
#endif
        if (tuned) {
            locked = collectSi(siDwellMs, mux);
        }
        if (locked) {
            for (const auto& svc : mux) {
                if (!names.empty()) names += ", ";
                names += svc.name;
                found.push_back(svc);
            }
        }
        char line[256];
        float snrDb = locked ? 22.0f : 0.0f;
        float sigDb = locked ? -40.0f : -120.0f;
#if defined(_WIN32) || defined(__linux__)
        if (usingUsbTuner_ && usbTuner_) {
            const Rtl2832uDvbtStats st = usbTuner_->lastTuneStats();
            const uint64_t tsKb = usbTuner_->tsBytesReceived() / 1024u;
            const std::string usbErr = usbTuner_->lastError();
            snrDb = st.snrDb;
            sigDb = st.signalDb;
            if (!usbTuner_->isOpen() && !usbErr.empty()) {
                fatalError = usbErr;
                std::snprintf(line, sizeof(line), "Ch %d (%.0f MHz)  ERROR: %s",
                              ch.channel, ch.centerHz / 1e6, usbErr.c_str());
                std::lock_guard<std::mutex> lock(mu_);
                status_.channel = ch.channel;
                status_.frequencyHz = ch.centerHz;
                status_.locked = false;
                status_.hasLock = false;
                status_.scanLine = line;
                status_.message = line;
                break;
            }
            if (locked) {
                std::snprintf(line, sizeof(line), "Ch %d (%.0f MHz)  FSM=%u  SNR=%.1f dB  TS=%llu KB%s%s",
                              ch.channel, ch.centerHz / 1e6, st.fsmStage, st.snrDb,
                              static_cast<unsigned long long>(tsKb),
                              names.empty() ? "" : " — ", names.c_str());
            } else if (tuned) {
                std::snprintf(line, sizeof(line), "Ch %d (%.0f MHz)  FSM=%u  SNR=%.1f dB  TS=%llu KB (no SI)",
                              ch.channel, ch.centerHz / 1e6, st.fsmStage, st.snrDb,
                              static_cast<unsigned long long>(tsKb));
            } else if (!usbErr.empty()) {
                std::snprintf(line, sizeof(line), "Ch %d (%.0f MHz)  %s",
                              ch.channel, ch.centerHz / 1e6, usbErr.c_str());
            } else {
                std::snprintf(line, sizeof(line), "Ch %d (%.0f MHz)  FSM=%u  no lock",
                              ch.channel, ch.centerHz / 1e6, st.fsmStage);
            }
        } else {
            std::snprintf(line, sizeof(line), "Ch %d — %.0f MHz — %s%s", ch.channel, ch.centerHz / 1e6,
                          locked ? "Locked" : "no lock", names.empty() ? "" : (": " + names).c_str());
        }
#else
        std::snprintf(line, sizeof(line), "Ch %d — %.0f MHz — %s%s", ch.channel, ch.centerHz / 1e6,
                      locked ? "Locked" : "no lock", names.empty() ? "" : (": " + names).c_str());
#endif
        std::lock_guard<std::mutex> lock(mu_);
        status_.channel = ch.channel;
        status_.frequencyHz = ch.centerHz;
        status_.locked = locked;
        status_.hasLock = locked;
        status_.scanProgress = static_cast<float>(i + 1) / static_cast<float>(sweep.size());
        status_.scanLine = line;
        status_.snrDb = snrDb;
        status_.signalDb = sigDb;
        status_.message = line;
    }
    const bool stopped = !scanning_.load();
    commitScanResults(std::move(found));
    scanning_ = false;
    std::lock_guard<std::mutex> lock(mu_);
    status_.scanning = false;
    status_.scanProgress = 1.0f;
    if (!fatalError.empty()) status_.message = "Scan failed: " + fatalError;
    else if (services_.empty()) status_.message = stopped ? "Scan stopped with no channels" : "Scan complete with no channels";
    else if (stopped) status_.message = "Scan stopped";
    else status_.message = "Scan complete";
}

bool DvbtEngine::tuneHardware(const DvbtRfChannel& ch, bool forScan) {
#ifdef __linux__
    auto cancelFn = [this, forScan] { return lockWaitCancelled(forScan); };
    // Primary unified libusb path (matches Windows): use RTL2832U + R820T userspace driver
    // whenever an RTL2832U dongle is present, avoiding kernel dvb_usb_rtl28xxu zigzag and
    // detach/reattach instability.
    if (usbTuner_ && (usbTuner_->isOpen() || rtl2832uUsbDevicePresent(true))) {
        {
            std::lock_guard<std::mutex> lock(hwMu_);
            if (dvrFd_ >= 0) { ::close(dvrFd_); dvrFd_ = -1; }
            if (demuxFd_ >= 0) { ::close(demuxFd_); demuxFd_ = -1; }
            if (frontendFd_ >= 0) { ::close(frontendFd_); frontendFd_ = -1; }
            usingUsbTuner_ = true;
        }
        return usbTuner_->openAndTune(ch.centerHz, ch.bandwidthHz, cancelFn);
    }
    // Automatic fallback to Linux kernel /dev/dvb/adapterN/frontend0 for non-RTL2832U tuners
    // or builds without libusb-1.0.
    {
        std::lock_guard<std::mutex> lock(hwMu_);
        closeHardwareLocked();
        usingUsbTuner_ = false;
        const auto dir = findDvbtAdapterDir();
        const std::string frontendPath = dir.empty() ? std::string() : (dir / "frontend0").string();
        frontendFd_ = frontendPath.empty() ? -1 : ::open(frontendPath.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (frontendFd_ < 0) return false;
        dtv_property props[12]{};
        dtv_property clear{};
        clear.cmd = DTV_CLEAR;
        dtv_properties clearCmd{1, &clear};
        ioctl(frontendFd_, FE_SET_PROPERTY, &clearCmd);

        props[0].cmd = DTV_DELIVERY_SYSTEM;
        props[0].u.data = SYS_DVBT;
        props[1].cmd = DTV_FREQUENCY;
        props[1].u.data = static_cast<uint32_t>(ch.centerHz);
        props[2].cmd = DTV_BANDWIDTH_HZ;
        props[2].u.data = static_cast<uint32_t>(ch.bandwidthHz);
        props[3].cmd = DTV_INVERSION;
        props[3].u.data = INVERSION_AUTO;
        props[4].cmd = DTV_CODE_RATE_HP;
        props[4].u.data = FEC_AUTO;
        props[5].cmd = DTV_CODE_RATE_LP;
        props[5].u.data = FEC_AUTO;
        props[6].cmd = DTV_MODULATION;
        props[6].u.data = QAM_AUTO;
        props[7].cmd = DTV_TRANSMISSION_MODE;
        props[7].u.data = TRANSMISSION_MODE_AUTO;
        props[8].cmd = DTV_GUARD_INTERVAL;
        props[8].u.data = GUARD_INTERVAL_AUTO;
        props[9].cmd = DTV_HIERARCHY;
        props[9].u.data = HIERARCHY_NONE;
        props[10].cmd = DTV_TUNE;
        dtv_properties cmd{11, props};
        if (ioctl(frontendFd_, FE_SET_PROPERTY, &cmd) != 0) {
            closeHardwareLocked();
            return false;
        }
    }
    const int waitMs = forScan ? 4500 : 5500;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (lockWaitCancelled(forScan)) return false;
        fe_status_t st = static_cast<fe_status_t>(0);
        bool locked = false;
        {
            std::lock_guard<std::mutex> lock(hwMu_);
            if (frontendFd_ < 0) return false;
            locked = ioctl(frontendFd_, FE_READ_STATUS, &st) == 0 && (st & FE_HAS_LOCK);
        }
        if (locked) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
    return false;
#elif defined(_WIN32)
    auto cancelFn = [this, forScan] { return lockWaitCancelled(forScan); };
    // Primary unified WinUSB path: use RTL2832U + R820T userspace libusb driver whenever available.
    if (usbTuner_ && (usbTuner_->isOpen() || rtl2832uUsbDevicePresent(true) || !winBdaTunerPresent())) {
        if (winTuner_ && winTuner_->isOpen()) winTuner_->close();
        usingUsbTuner_ = true;
        return usbTuner_->openAndTune(ch.centerHz, ch.bandwidthHz, cancelFn);
    }
    // Automatic fallback to Windows BDA only if no WinUSB RTL2832U dongle is present.
    if (usbTuner_ && usbTuner_->isOpen()) usbTuner_->close();
    usingUsbTuner_ = false;
    if (!winTuner_) return false;
    return winTuner_->openAndTune(ch.centerHz, ch.bandwidthHz, cancelFn);
#else
    (void)ch;
    (void)forScan;
    return false;
#endif
}

bool DvbtEngine::readHardwareStats(DvbtStatus& st) {
#ifdef __linux__
    if (scanning_.load()) return false;
    if (usingUsbTuner_) {
        if (!usbTuner_) return false;
        Rtl2832uDvbtStats usb{};
        if (!usbTuner_->readStats(usb)) return false;
        st.hasSignal = usb.hasSignal;
        st.hasCarrier = usb.hasCarrier;
        st.hasViterbi = usb.hasViterbi;
        st.hasSync = usb.hasSync;
        st.hasLock = usb.hasLock;
        st.locked = usb.hasLock;
        st.signalDb = usb.signalDb;
        st.snrDb = usb.snrDb;
        st.ber = usb.ber;
        st.uncorrected = usb.uncorrected;
        return true;
    }
    std::lock_guard<std::mutex> lock(hwMu_);
    if (frontendFd_ < 0) return false;
    fe_status_t fes = static_cast<fe_status_t>(0);
    if (ioctl(frontendFd_, FE_READ_STATUS, &fes) != 0) return false;
    st.hasSignal = (fes & FE_HAS_SIGNAL) != 0;
    st.hasCarrier = (fes & FE_HAS_CARRIER) != 0;
    st.hasViterbi = (fes & FE_HAS_VITERBI) != 0;
    st.hasSync = (fes & FE_HAS_SYNC) != 0;
    st.hasLock = (fes & FE_HAS_LOCK) != 0;
    st.locked = st.hasLock;
    uint16_t strength = 0;
    uint16_t snr = 0;
    uint32_t ber = 0;
    uint32_t unc = 0;
    ioctl(frontendFd_, FE_READ_SIGNAL_STRENGTH, &strength);
    ioctl(frontendFd_, FE_READ_SNR, &snr);
    ioctl(frontendFd_, FE_READ_BER, &ber);
    ioctl(frontendFd_, FE_READ_UNCORRECTED_BLOCKS, &unc);
    st.signalDb = -100.0f + (static_cast<float>(strength) / 65535.0f) * 70.0f;
    st.snrDb = static_cast<float>(snr) / 65535.0f * 30.0f;
    st.ber = ber;
    st.uncorrected = unc;

    dtv_property props[2]{};
    props[0].cmd = DTV_STAT_SIGNAL_STRENGTH;
    props[1].cmd = DTV_STAT_CNR;
    dtv_properties cmd{2, props};
    if (ioctl(frontendFd_, FE_GET_PROPERTY, &cmd) == 0) {
        if (props[0].u.st.len > 0 && props[0].u.st.stat[0].scale == FE_SCALE_DECIBEL) {
            st.signalDb = static_cast<float>(props[0].u.st.stat[0].svalue) / 1000.0f;
        }
        if (props[1].u.st.len > 0 && props[1].u.st.stat[0].scale == FE_SCALE_DECIBEL) {
            st.snrDb = static_cast<float>(props[1].u.st.stat[0].svalue) / 1000.0f;
        }
    }
    return true;
#elif defined(_WIN32)
    // During an active scan, scanLoop() owns the tuner and updates status_ directly.
    if (scanning_.load()) return false;
    if (usingUsbTuner_) {
        if (!usbTuner_) return false;
        Rtl2832uDvbtStats usb{};
        if (!usbTuner_->readStats(usb)) return false;
        st.hasSignal = usb.hasSignal;
        st.hasCarrier = usb.hasCarrier;
        st.hasViterbi = usb.hasViterbi;
        st.hasSync = usb.hasSync;
        st.hasLock = usb.hasLock;
        st.locked = usb.hasLock;
        st.signalDb = usb.signalDb;
        st.snrDb = usb.snrDb;
        st.ber = usb.ber;
        st.uncorrected = usb.uncorrected;
        return true;
    }
    if (!winTuner_) return false;
    WinBdaStats bda{};
    if (!winTuner_->readStats(bda)) return false;
    st.hasSignal = bda.hasSignal;
    st.hasCarrier = bda.hasCarrier;
    st.hasViterbi = bda.hasViterbi;
    st.hasSync = bda.hasSync;
    st.hasLock = bda.hasLock;
    st.locked = bda.hasLock;
    st.signalDb = bda.signalDb;
    st.snrDb = bda.snrDb;
    return true;
#else
    (void)st;
    return false;
#endif
}

void DvbtEngine::closeHardwareLocked() {
#ifdef __linux__
    if (usbTuner_) usbTuner_->close();
    usingUsbTuner_ = false;
    if (dvrFd_ >= 0) {
        ::close(dvrFd_);
        dvrFd_ = -1;
    }
    if (demuxFd_ >= 0) {
        ::close(demuxFd_);
        demuxFd_ = -1;
    }
    if (frontendFd_ >= 0) {
        ::close(frontendFd_);
        frontendFd_ = -1;
    }
#elif defined(_WIN32)
    if (usbTuner_) usbTuner_->close();
    if (winTuner_) winTuner_->close();
    usingUsbTuner_ = false;
#endif
}

void DvbtEngine::closeHardware() {
#if defined(__linux__) || defined(_WIN32)
    std::lock_guard<std::mutex> lock(hwMu_);
    closeHardwareLocked();
#endif
}

bool DvbtEngine::collectSi(int dwellMs, std::vector<DvbtService>& found) {
#ifdef __linux__
    if (usingUsbTuner_) {
        if (!usbTuner_ || !usbTuner_->isOpen()) return false;
        MpegTsParser parser;
        std::vector<uint8_t> buf(188 * 128);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(dwellMs);
        size_t totalTsBytes = 0;
        while (scanning_.load() && std::chrono::steady_clock::now() < deadline) {
            const size_t n = usbTuner_->readTs(buf.data(), buf.size(), 50);
            if (n > 0) {
                totalTsBytes += n;
                parser.push(buf.data(), n);
            }
            if (parser.havePat() && parser.haveSdt() && parser.haveNit()) break;
        }
        {
            char diag[192];
            const uint64_t rawBytes = usbTuner_->rawBytesReceived();
            std::snprintf(diag, sizeof(diag),
                          "collectSi: rawBytes=%llu tsBytes=%zu pat=%d sdt=%d nit=%d services=%zu",
                          static_cast<unsigned long long>(rawBytes), totalTsBytes,
                          parser.havePat() ? 1 : 0, parser.haveSdt() ? 1 : 0,
                          parser.haveNit() ? 1 : 0, parser.services().size());
            dvbtDiagLog(diag);
        }
        int channel = 0;
        double freq = 0.0;
        {
            std::lock_guard<std::mutex> lock(mu_);
            channel = status_.channel;
            freq = status_.frequencyHz;
        }
        bool any = false;
        for (const auto& ts : parser.services()) {
            if (ts.name.empty() && ts.videoPid == 0) continue;
            DvbtService svc;
            svc.channel = channel;
            svc.frequencyHz = freq;
            svc.serviceId = ts.programNumber;
            svc.videoPid = ts.videoPid;
            svc.audioPid = ts.audioPid;
            svc.lcn = ts.lcn;
            svc.name = ts.name.empty() ? ("Service " + std::to_string(ts.programNumber)) : ts.name;
            svc.provider = ts.provider;
            found.push_back(std::move(svc));
            any = true;
        }
        return any || parser.havePat();
    }
    const std::string demuxPath = dvbtDemuxPath();
    const int demux = demuxPath.empty() ? -1 : ::open(demuxPath.c_str(), O_RDWR | O_NONBLOCK);
    if (demux < 0) return false;
    dmx_pes_filter_params pes{};
    pes.pid = 0x2000;
    pes.input = DMX_IN_FRONTEND;
    pes.output = DMX_OUT_TS_TAP;
    pes.pes_type = DMX_PES_OTHER;
    pes.flags = DMX_IMMEDIATE_START;
    ioctl(demux, DMX_SET_BUFFER_SIZE, static_cast<unsigned long>(1024 * 1024));
    if (ioctl(demux, DMX_SET_PES_FILTER, &pes) != 0) {
        ::close(demux);
        return false;
    }
    const std::string dvrPath = dvbtDvrPath();
    const int dvr = dvrPath.empty() ? -1 : ::open(dvrPath.c_str(), O_RDONLY | O_NONBLOCK);
    if (dvr < 0) {
        ::close(demux);
        return false;
    }
    MpegTsParser parser;
    std::vector<uint8_t> buf(188 * 128);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(dwellMs);
    while (scanning_.load() && std::chrono::steady_clock::now() < deadline) {
        const ssize_t n = ::read(dvr, buf.data(), buf.size());
        if (n > 0) parser.push(buf.data(), static_cast<size_t>(n));
        else if (n < 0 && errno == EOVERFLOW) continue;
        else std::this_thread::sleep_for(std::chrono::milliseconds(20));
        if (parser.havePat() && parser.haveSdt() && parser.haveNit()) break;
    }
    ::close(dvr);
    ::close(demux);
    int channel = 0;
    double freq = 0.0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        channel = status_.channel;
        freq = status_.frequencyHz;
    }
    bool any = false;
    for (const auto& ts : parser.services()) {
        if (ts.name.empty() && ts.videoPid == 0) continue;
        DvbtService svc;
        svc.channel = channel;
        svc.frequencyHz = freq;
        svc.serviceId = ts.programNumber;
        svc.videoPid = ts.videoPid;
        svc.audioPid = ts.audioPid;
        svc.lcn = ts.lcn;
        svc.name = ts.name.empty() ? ("Service " + std::to_string(ts.programNumber)) : ts.name;
        svc.provider = ts.provider;
        found.push_back(std::move(svc));
        any = true;
    }
    return any || parser.havePat();
#elif defined(_WIN32)
    const bool tunerOpen = usingUsbTuner_ ? (usbTuner_ && usbTuner_->isOpen()) : (winTuner_ && winTuner_->isOpen());
    if (!tunerOpen) return false;
    MpegTsParser parser;
    std::vector<uint8_t> buf(188 * 128);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(dwellMs);
    size_t totalTsBytes = 0;
    while (scanning_.load() && std::chrono::steady_clock::now() < deadline) {
        const size_t n = usingUsbTuner_ ? usbTuner_->readTs(buf.data(), buf.size(), 50)
                                        : winTuner_->readTs(buf.data(), buf.size(), 50);
        if (n > 0) {
            totalTsBytes += n;
            parser.push(buf.data(), n);
        }
        if (parser.havePat() && parser.haveSdt() && parser.haveNit()) break;
    }
    {
        char diag[192];
        const uint64_t rawBytes = (usingUsbTuner_ && usbTuner_) ? usbTuner_->rawBytesReceived() : 0;
        std::snprintf(diag, sizeof(diag),
                      "collectSi: rawBytes=%llu tsBytes=%zu pat=%d sdt=%d nit=%d services=%zu",
                      static_cast<unsigned long long>(rawBytes), totalTsBytes,
                      parser.havePat() ? 1 : 0, parser.haveSdt() ? 1 : 0,
                      parser.haveNit() ? 1 : 0, parser.services().size());
        dvbtDiagLog(diag);
    }
    int channel = 0;
    double freq = 0.0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        channel = status_.channel;
        freq = status_.frequencyHz;
    }
    bool any = false;
    for (const auto& ts : parser.services()) {
        if (ts.name.empty() && ts.videoPid == 0) continue;
        DvbtService svc;
        svc.channel = channel;
        svc.frequencyHz = freq;
        svc.serviceId = ts.programNumber;
        svc.videoPid = ts.videoPid;
        svc.audioPid = ts.audioPid;
        svc.lcn = ts.lcn;
        svc.name = ts.name.empty() ? ("Service " + std::to_string(ts.programNumber)) : ts.name;
        svc.provider = ts.provider;
        found.push_back(std::move(svc));
        any = true;
    }
    return any || parser.havePat();
#else
    (void)dwellMs;
    (void)found;
    return false;
#endif
}

void DvbtEngine::playbackLoop() {
#ifdef __linux__
    if (playStop_.load()) {
        playing_ = false;
        return;
    }
    DvbtService chosen;
    {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto& svc : services_) {
            if (svc.name == status_.playingName) chosen = svc;
        }
    }
    const DvbtRfChannel* rf = findDvbtChannel(chosen.channel);
    if (!rf || !tuneHardware(*rf, false)) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!playStop_.load()) {
            const std::string err = (usingUsbTuner_ && usbTuner_) ? usbTuner_->lastError() : std::string();
            status_.message = err.empty() ? "Could not lock the multiplex" : err;
        }
        playing_ = false;
        return;
    }
    if (usingUsbTuner_) {
        if (playStop_.load()) {
            playing_ = false;
            return;
        }
        decodeLoop(-1, chosen.serviceId, false, false);
        return;
    }
    int dvrFd = -1;
    {
        std::lock_guard<std::mutex> lock(hwMu_);
        const std::string demuxPath = dvbtDemuxPath();
        const std::string dvrPath = dvbtDvrPath();
        demuxFd_ = demuxPath.empty() ? -1 : ::open(demuxPath.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        dvrFd_ = dvrPath.empty() ? -1 : ::open(dvrPath.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (demuxFd_ < 0 || dvrFd_ < 0) {
            closeHardwareLocked();
            std::lock_guard<std::mutex> statusLock(mu_);
            status_.message = "Could not open the DVB demux";
            playing_ = false;
            return;
        }
        ioctl(demuxFd_, DMX_SET_BUFFER_SIZE, static_cast<unsigned long>(1024 * 1024));
        dmx_pes_filter_params pes{};
        pes.pid = 0x2000;
        pes.input = DMX_IN_FRONTEND;
        pes.output = DMX_OUT_TS_TAP;
        pes.pes_type = DMX_PES_OTHER;
        pes.flags = DMX_IMMEDIATE_START;
        ioctl(demuxFd_, DMX_SET_PES_FILTER, &pes);
        dvrFd = dvrFd_;
    }
    if (playStop_.load()) {
        playing_ = false;
        return;
    }
    decodeLoop(dvrFd, chosen.serviceId, false, false);
#elif defined(_WIN32)
    if (playStop_.load()) {
        playing_ = false;
        return;
    }
    DvbtService chosen;
    {
        std::lock_guard<std::mutex> lock(mu_);
        for (const auto& svc : services_) {
            if (svc.name == status_.playingName) chosen = svc;
        }
    }
    const DvbtRfChannel* rf = findDvbtChannel(chosen.channel);
    if (!rf || !tuneHardware(*rf, false)) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!playStop_.load()) {
            const std::string err = usingUsbTuner_
                ? (usbTuner_ ? usbTuner_->lastError() : std::string())
                : (winTuner_ ? winTuner_->lastError() : std::string());
            status_.message = err.empty() ? "Could not lock the multiplex" : err;
        }
        playing_ = false;
        return;
    }
    if (playStop_.load()) {
        playing_ = false;
        return;
    }
    decodeLoopWin(chosen.serviceId, chosen.videoPid == 0);
#else
    playing_ = false;
#endif
}

void DvbtEngine::reapPopOut() {
#ifdef __linux__
    const pid_t pid = popPid_.load();
    if (pid <= 0) return;
    if (waitpid(pid, nullptr, WNOHANG) == pid) popPid_.store(-1);
#endif
}

void DvbtEngine::stopPopOut() {
#ifdef __linux__
    const pid_t pid = popPid_.exchange(-1);
    if (pid <= 0) return;
    kill(pid, SIGTERM);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (std::chrono::steady_clock::now() < deadline) {
        if (waitpid(pid, nullptr, WNOHANG) == pid) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    kill(pid, SIGKILL);
    waitpid(pid, nullptr, 0);
#endif
}


#ifdef __linux__
// Linux TV service demux (v1.0.28).
// The Linux decoder used to hand the whole multiplex to FFmpeg and select the
// channel with "-map 0:p:<sid>:v:0?" / "-map 0:p:<sid>:a:0?". The trailing "?"
// makes a map optional: when the selected program has no video (or no audio)
// stream, FFmpeg ignores that map and falls back to its default choice, which is
// another service's stream. Result: picture from one channel, sound from another
// (e.g. Great! Player, sid 28352, saved with video_pid 0 / audio_pid 0).
// This filter keeps only PAT, the selected service's PMT, its PCR, video and
// audio PIDs, learned from the live PAT/PMT, and drops everything else.
class LinuxServiceDemux {
public:
    explicit LinuxServiceDemux(uint16_t serviceId) : sid_(serviceId) {}

    bool pmtSeen() const { return pmtSeen_; }
    int videoPid() const { return videoPid_; }
    int audioPid() const { return audioPid_; }
    uint16_t pmtPid() const { return pmtPid_; }

    void filter(const uint8_t* data, size_t n, std::vector<uint8_t>& out) {
        carry_.insert(carry_.end(), data, data + n);
        size_t pos = 0;
        while (pos < carry_.size()) {
            if (!aligned_) {
                size_t found = carry_.size();
                for (size_t i = pos; i < carry_.size(); ++i) {
                    if (carry_[i] != 0x47) continue;
                    if (i + 188 < carry_.size() && carry_[i + 188] != 0x47) continue;
                    if (i + 376 < carry_.size() && carry_[i + 376] != 0x47) continue;
                    found = i;
                    break;
                }
                if (found == carry_.size()) {
                    // keep the last bytes in case a sync run straddles reads
                    pos = carry_.size() > 376 ? carry_.size() - 376 : pos;
                    break;
                }
                pos = found;
                aligned_ = true;
            }
            if (carry_.size() - pos < 188) break;
            const uint8_t* pkt = carry_.data() + pos;
            if (pkt[0] != 0x47) {
                aligned_ = false;
                continue;
            }
            handlePacket(pkt, out);
            pos += 188;
        }
        carry_.erase(carry_.begin(), carry_.begin() + static_cast<std::ptrdiff_t>(pos));
    }

private:
    uint16_t sid_;
    std::vector<uint8_t> carry_;
    bool aligned_ = false;
    int pmtPid_ = -1;
    bool pmtSeen_ = false;
    int pcrPid_ = -1;
    int videoPid_ = -1;
    int audioPid_ = -1;
    std::vector<uint8_t> patSec_;
    std::vector<uint8_t> pmtSec_;
    bool patActive_ = false;
    bool pmtActive_ = false;

    static int pidOf(const uint8_t* p) { return ((p[1] & 0x1f) << 8) | p[2]; }

    void handlePacket(const uint8_t* pkt, std::vector<uint8_t>& out) {
        const int pid = pidOf(pkt);
        const bool tei = (pkt[1] & 0x80) != 0;
        if (!tei && pid == 0) collect(pkt, patSec_, patActive_, true);
        else if (!tei && pmtPid_ >= 0 && pid == pmtPid_) collect(pkt, pmtSec_, pmtActive_, false);
        if (!pmtSeen_) return;  // hold everything until the service's PMT is known
        const bool keep = pid == 0 || pid == pmtPid_ || pid == pcrPid_ ||
                          (videoPid_ >= 0 && pid == videoPid_) || (audioPid_ >= 0 && pid == audioPid_);
        if (keep) out.insert(out.end(), pkt, pkt + 188);
    }

    // Gather PSI sections for one table PID (single-packet and multi-packet).
    void collect(const uint8_t* pkt, std::vector<uint8_t>& sec, bool& active, bool pat) {
        const int afc = (pkt[3] >> 4) & 3;
        if ((afc & 1) == 0) return;
        size_t off = 4;
        if (afc & 2) off += 1 + pkt[4];
        if (off >= 188) return;
        const bool pusi = (pkt[1] & 0x40) != 0;
        if (pusi) {
            const size_t pointer = pkt[off];
            off += 1 + pointer;
            active = true;
            sec.clear();
        } else if (!active) {
            return;
        }
        while (off < 188) {
            if (sec.empty() && pkt[off] == 0xff) { active = false; return; }
            sec.push_back(pkt[off++]);
            if (sec.size() >= 3) {
                const size_t total = 3 + (((sec[1] & 0x0f) << 8) | sec[2]);
                if (total > 1024) { active = false; sec.clear(); return; }
                if (sec.size() == total) {
                    if (MpegTsParser::crc32Mpeg(sec.data(), sec.size()) == 0) {
                        if (pat) parsePat(sec);
                        else parsePmt(sec);
                    }
                    sec.clear();
                    // another section may follow in this packet
                }
            }
        }
    }

    void parsePat(const std::vector<uint8_t>& s) {
        if (s[0] != 0x00 || s.size() < 12) return;
        for (size_t i = 8; i + 4 <= s.size() - 4; i += 4) {
            const uint16_t prog = static_cast<uint16_t>((s[i] << 8) | s[i + 1]);
            const uint16_t pid = static_cast<uint16_t>(((s[i + 2] & 0x1f) << 8) | s[i + 3]);
            if (prog == sid_) {
                if (pmtPid_ != pid) {
                    pmtPid_ = pid;
                    pmtSeen_ = false;
                    pmtSec_.clear();
                    pmtActive_ = false;
                }
            }
        }
    }

    void parsePmt(const std::vector<uint8_t>& s) {
        if (s[0] != 0x02 || s.size() < 16) return;
        const uint16_t prog = static_cast<uint16_t>((s[3] << 8) | s[4]);
        if (prog != sid_) return;
        pcrPid_ = ((s[8] & 0x1f) << 8) | s[9];
        const size_t infoLen = ((s[10] & 0x0f) << 8) | s[11];
        size_t i = 12 + infoLen;
        const size_t end = s.size() - 4;
        int video = -1;
        int audio = -1;
        while (i + 5 <= end) {
            const uint8_t type = s[i];
            const int epid = ((s[i + 1] & 0x1f) << 8) | s[i + 2];
            const size_t esLen = ((s[i + 3] & 0x0f) << 8) | s[i + 4];
            if ((type == 0x01 || type == 0x02 || type == 0x1b || type == 0x24) && video < 0) {
                video = epid;
            } else if ((type == 0x03 || type == 0x04 || type == 0x0f || type == 0x11 || type == 0x81) && audio < 0) {
                audio = epid;
            } else if (type == 0x06 && audio < 0) {
                size_t d = i + 5;
                const size_t dend = std::min(end, i + 5 + esLen);
                while (d + 2 <= dend) {
                    const uint8_t tag = s[d];
                    const uint8_t len = s[d + 1];
                    if (tag == 0x6a || tag == 0x7a) audio = epid;
                    d += 2 + len;
                }
            }
            i += 5 + esLen;
        }
        videoPid_ = video;
        audioPid_ = audio;
        pmtSeen_ = true;
    }
};
#endif

void DvbtEngine::decodeLoop(int tsFd, uint16_t serviceId, bool closeTsFd, bool loopFile) {
#ifdef __linux__
    auto closeTs = [&] {
        if (closeTsFd && tsFd >= 0) {
            ::close(tsFd);
            tsFd = -1;
        }
    };
    auto setMessage = [&](const std::string& text) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.message = text;
    };

    int inPipe[2] = {-1, -1};
    int videoPipe[2] = {-1, -1};
    int audioPipe[2] = {-1, -1};
    auto makePipe = [](int fds[2]) {
        if (pipe2(fds, O_CLOEXEC) == 0) return true;
        if (pipe(fds) != 0) return false;
        fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        fcntl(fds[1], F_SETFD, FD_CLOEXEC);
        return true;
    };
    // serviceId > 0: learn the service's own PIDs from PAT/PMT first, then start
    // FFmpeg mapped to exactly those PIDs (see LinuxServiceDemux).
    LinuxServiceDemux demux(serviceId);
    const bool demuxService = serviceId > 0;
    bool ffmpegStarted = false;
    pid_t pid = -1;
    int svcVideoPid = -1;
    int svcAudioPid = -1;
    // v1.0.29: create the pipes before the reader threads start. In v1.0.28 the
    // pipes were created inside startFfmpeg(), which for a selected service runs
    // only after its PMT is known, so the readers captured videoPipe[0] /
    // audioPipe[0] while they were still -1 and exited immediately.
    if (!makePipe(inPipe) || !makePipe(videoPipe) || !makePipe(audioPipe)) {
        setMessage("Could not create ffmpeg pipes");
        playing_ = false;
        closeTs();
        return;
    }
    auto startFfmpeg = [&]() -> bool {
    pid = fork();
    if (pid < 0) {
        ::close(inPipe[0]);
        ::close(inPipe[1]);
        ::close(videoPipe[0]);
        ::close(videoPipe[1]);
        ::close(audioPipe[0]);
        ::close(audioPipe[1]);
        setMessage("Could not start ffmpeg");
        playing_ = false;
        closeTs();
        return false;
    }
    if (pid == 0) {
        std::signal(SIGPIPE, SIG_IGN);
        if (demuxService) {
            auto relocate2 = [](int fd) {
                if (fd > 3) return fd;
                return fcntl(fd, F_DUPFD_CLOEXEC, 4);
            };
            auto adopt2 = [](int from, int to) {
                if (from != to) dup2(from, to);
                else fcntl(to, F_SETFD, 0);
            };
            const int inFd2 = relocate2(inPipe[0]);
            const int videoFd2 = relocate2(videoPipe[1]);
            const int audioFd2 = relocate2(audioPipe[1]);
            if (inFd2 < 0 || videoFd2 < 0 || audioFd2 < 0) _exit(127);
            adopt2(inFd2, STDIN_FILENO);
            // Unused outputs go to /dev/null so stdout is never left as the
            // parent's stdout and fd 3 is never left as an unrelated fd.
            auto devNull2 = [](int to) {
                const int nul = ::open("/dev/null", O_WRONLY | O_CLOEXEC);
                if (nul < 0) _exit(127);
                if (nul != to) {
                    if (dup2(nul, to) < 0) _exit(127);
                    ::close(nul);
                } else {
                    fcntl(to, F_SETFD, 0);
                }
            };
            if (svcVideoPid >= 0) adopt2(videoFd2, STDOUT_FILENO);
            else devNull2(STDOUT_FILENO);
            if (svcAudioPid >= 0) adopt2(audioFd2, 3);
            else devNull2(3);
            const long maxFd2 = sysconf(_SC_OPEN_MAX);
            const int limit2 = maxFd2 > 0 && maxFd2 < 4096 ? static_cast<int>(maxFd2) : 4096;
            for (int fd = 4; fd < limit2; ++fd) ::close(fd);
            char mv[32];
            char ma[32];
            std::snprintf(mv, sizeof(mv), "0:i:%d", svcVideoPid);
            std::snprintf(ma, sizeof(ma), "0:i:%d", svcAudioPid);
            std::vector<const char*> args = {"ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-probesize",
                                             "3000000", "-analyzeduration", "3000000", "-err_detect", "ignore_err",
                                             "-f", "mpegts", "-i", "pipe:0"};
            if (svcVideoPid >= 0) {
                args.insert(args.end(), {"-map", mv, "-vf", "scale=640:360,fps=25", "-pix_fmt", "rgb24", "-f", "rawvideo", "pipe:1"});
            }
            if (svcAudioPid >= 0) {
                args.insert(args.end(), {"-map", ma, "-ac", "1", "-ar", "48000", "-f", "f32le", "pipe:3"});
            }
            args.push_back(nullptr);
            execvp("ffmpeg", const_cast<char* const*>(args.data()));
            _exit(127);
        }
        auto relocate = [](int fd) {
            if (fd > 3) return fd;
            return fcntl(fd, F_DUPFD_CLOEXEC, 4);
        };
        auto adopt = [](int from, int to) {
            if (from != to) dup2(from, to);
            else fcntl(to, F_SETFD, 0);
        };
        const int inFd = relocate(inPipe[0]);
        const int videoFd = relocate(videoPipe[1]);
        const int audioFd = relocate(audioPipe[1]);
        if (inFd < 0 || videoFd < 0 || audioFd < 0) _exit(127);
        adopt(inFd, STDIN_FILENO);
        adopt(videoFd, STDOUT_FILENO);
        adopt(audioFd, 3);
        const long maxFd = sysconf(_SC_OPEN_MAX);
        const int limit = maxFd > 0 && maxFd < 4096 ? static_cast<int>(maxFd) : 4096;
        for (int fd = 4; fd < limit; ++fd) ::close(fd);
        char mapV[64];
        char mapA[64];
        if (serviceId > 0) {
            std::snprintf(mapV, sizeof(mapV), "0:p:%u:v:0?", static_cast<unsigned>(serviceId));
            std::snprintf(mapA, sizeof(mapA), "0:p:%u:a:0?", static_cast<unsigned>(serviceId));
        } else {
            std::snprintf(mapV, sizeof(mapV), "0:v:0?");
            std::snprintf(mapA, sizeof(mapA), "0:a:0?");
        }
        execlp("ffmpeg", "ffmpeg", "-nostdin", "-hide_banner", "-loglevel", "error", "-probesize", "3000000", "-analyzeduration",
               "3000000", "-err_detect", "ignore_err", "-f", "mpegts", "-i", "pipe:0", "-map", mapV, "-vf",
               "scale=640:360,fps=25", "-pix_fmt", "rgb24", "-f", "rawvideo", "pipe:1", "-map", mapA, "-ac", "1", "-ar",
               "48000", "-f", "f32le", "pipe:3", nullptr);
        _exit(127);
    }

    ::close(inPipe[0]);
    ::close(videoPipe[1]);
    ::close(audioPipe[1]);
    ffmpegPid_ = pid;
    if (playStop_.load()) kill(pid, SIGTERM);
    ffmpegStarted = true;
    return true;
    };
    if (!demuxService && !startFfmpeg()) return;

    if (!demuxService) {
    const int inFlags = fcntl(inPipe[1], F_GETFL, 0);
    if (inFlags >= 0) fcntl(inPipe[1], F_SETFL, inFlags | O_NONBLOCK);
    if (tsFd >= 0) {
        const int tsFlags = fcntl(tsFd, F_GETFL, 0);
        if (tsFlags >= 0) fcntl(tsFd, F_SETFL, tsFlags | O_NONBLOCK);
    }

    }
    std::thread videoReader([this, videoFd = videoPipe[0]] {
        const size_t frameBytes = static_cast<size_t>(frameW_) * static_cast<size_t>(frameH_) * 3u;
        std::vector<uint8_t> frame(frameBytes);
        size_t got = 0;
        while (!playStop_.load()) {
            const ssize_t n = ::read(videoFd, frame.data() + got, frameBytes - got);
            if (n > 0) {
                got += static_cast<size_t>(n);
                if (got == frameBytes) {
                    std::lock_guard<std::mutex> lock(mu_);
                    frame_ = frame;
                    frameSeq_++;
                    got = 0;
                }
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            break;
        }
    });
    std::thread audioReader([this, audioFd = audioPipe[0]] {
        float pcm[1024];
        uint8_t hold[sizeof(float)]{};
        size_t held = 0;
        while (!playStop_.load()) {
            uint8_t raw[sizeof(pcm)];
            const ssize_t n = ::read(audioFd, raw, sizeof(raw));
            if (n > 0) {
                size_t offset = 0;
                if (held > 0) {
                    while (held < sizeof(float) && offset < static_cast<size_t>(n)) hold[held++] = raw[offset++];
                    if (held == sizeof(float)) {
                        float sample = 0.0f;
                        std::memcpy(&sample, hold, sizeof(float));
                        audio_.write(&sample, 1);
                        held = 0;
                    }
                }
                const size_t bytes = static_cast<size_t>(n) - offset;
                const size_t samples = bytes / sizeof(float);
                if (samples > 0) {
                    std::memcpy(pcm, raw + offset, samples * sizeof(float));
                    audio_.write(pcm, samples);
                }
                const size_t rem = bytes % sizeof(float);
                if (rem > 0) {
                    std::memcpy(hold, raw + offset + samples * sizeof(float), rem);
                    held = rem;
                }
                continue;
            }
            if (n < 0 && errno == EINTR) continue;
            break;
        }
    });

    std::vector<uint8_t> ts(188 * 128);
    constexpr size_t kPendingLimit = 512 * 1024;
    std::vector<uint8_t> pending;
    size_t pendingOff = 0;
    bool pipeBroken = false;
    while (!playStop_.load() && !pipeBroken) {
        int status = 0;
        const pid_t waited = pid > 0 ? waitpid(pid, &status, WNOHANG) : 0;
        if (pid > 0 && waited == pid) {
            ffmpegPid_ = -1;
            if (WIFEXITED(status) && WEXITSTATUS(status) != 0) {
                setMessage("ffmpeg exited while decoding the transport stream");
            } else if (WIFSIGNALED(status)) {
                setMessage("ffmpeg stopped while decoding the transport stream");
            }
            playing_ = false;
            break;
        }

        auto flushPending = [&]() {
            while (pendingOff < pending.size() && !playStop_.load()) {
                const ssize_t wrote =
                    ::write(inPipe[1], pending.data() + pendingOff, pending.size() - pendingOff);
                if (wrote > 0) {
                    pendingOff += static_cast<size_t>(wrote);
                    continue;
                }
                if (wrote < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return;
                if (wrote < 0 && errno == EINTR) continue;
                if (wrote < 0 && errno == EPIPE) {
                    setMessage("ffmpeg closed the transport-stream pipe");
                    pipeBroken = true;
                }
                pending.clear();
                pendingOff = 0;
                return;
            }
            if (pendingOff >= pending.size()) {
                pending.clear();
                pendingOff = 0;
            }
        };

        if (tsFd < 0) {
            if (pendingOff < pending.size()) {
                pollfd pfd{};
                pfd.fd = inPipe[1];
                pfd.events = POLLOUT;
                poll(&pfd, 1, 10);
                flushPending();
            }
            if (pipeBroken || playStop_.load()) break;
            const bool canQueue = pending.empty() || (pendingOff == 0 && pending.size() < kPendingLimit);
            if (canQueue && usbTuner_ && usbTuner_->isOpen()) {
                const size_t n = usbTuner_->readTs(ts.data(), ts.size(), 25);
                if (n > 0) {
                    std::vector<uint8_t> kept;
                    const uint8_t* src = ts.data();
                    size_t srcN = n;
                    if (demuxService) {
                        demux.filter(ts.data(), n, kept);
                        src = kept.data();
                        srcN = kept.size();
                        if (!ffmpegStarted && demux.pmtSeen()) {
                            svcVideoPid = demux.videoPid();
                            svcAudioPid = demux.audioPid();
                            char diag[160];
                            std::snprintf(diag, sizeof(diag), "linux demux: service=%u pmt=%u video_pid=%d audio_pid=%d",
                                          static_cast<unsigned>(serviceId), static_cast<unsigned>(demux.pmtPid()),
                                          svcVideoPid, svcAudioPid);
                            dvbtDiagLog(diag);
                            if (svcVideoPid < 0 && svcAudioPid < 0) {
                                setMessage("This channel has no picture or sound stream");
                                break;
                            }
                            if (!startFfmpeg()) break;
                            const int fl = fcntl(inPipe[1], F_GETFL, 0);
                            if (fl >= 0) fcntl(inPipe[1], F_SETFL, fl | O_NONBLOCK);
                        }
                        if (!ffmpegStarted) continue;
                    }
                    if (srcN == 0) continue;
                    if (pending.empty()) {
                        pending.assign(src, src + srcN);
                        pendingOff = 0;
                    } else {
                        pending.insert(pending.end(), src, src + srcN);
                    }
                    flushPending();
                    if (!pending.empty() && pendingOff == 0 && pending.size() > kPendingLimit) {
                        pending.clear();
                    }
                }
            } else if (!usbTuner_ || !usbTuner_->isOpen()) {
                setMessage("NESDR dongle disconnected");
                break;
            }
        } else {
            pollfd fds[2]{};
            fds[0].fd = tsFd;
            fds[0].events = POLLIN;
            fds[1].fd = inPipe[1];
            fds[1].events = POLLOUT;
            const int ready = poll(fds, pendingOff < pending.size() ? 2 : 1, 20);
            if (ready < 0 && errno != EINTR) break;

            if (pendingOff < pending.size()) flushPending();
            if (pipeBroken || playStop_.load()) break;

            const bool canQueue = pending.empty() || (pendingOff == 0 && pending.size() < kPendingLimit);
            if (canQueue && (fds[0].revents & (POLLIN | POLLHUP | POLLERR))) {
                const ssize_t n = ::read(tsFd, ts.data(), ts.size());
                if (n > 0) {
                    std::vector<uint8_t> kept;
                    const uint8_t* src = ts.data();
                    size_t srcN = static_cast<size_t>(n);
                    if (demuxService) {
                        demux.filter(ts.data(), static_cast<size_t>(n), kept);
                        src = kept.data();
                        srcN = kept.size();
                        if (!ffmpegStarted && demux.pmtSeen()) {
                            svcVideoPid = demux.videoPid();
                            svcAudioPid = demux.audioPid();
                            char diag[160];
                            std::snprintf(diag, sizeof(diag), "linux demux: service=%u pmt=%u video_pid=%d audio_pid=%d",
                                          static_cast<unsigned>(serviceId), static_cast<unsigned>(demux.pmtPid()),
                                          svcVideoPid, svcAudioPid);
                            dvbtDiagLog(diag);
                            if (svcVideoPid < 0 && svcAudioPid < 0) {
                                setMessage("This channel has no picture or sound stream");
                                break;
                            }
                            if (!startFfmpeg()) break;
                            const int fl = fcntl(inPipe[1], F_GETFL, 0);
                            if (fl >= 0) fcntl(inPipe[1], F_SETFL, fl | O_NONBLOCK);
                        }
                        if (!ffmpegStarted) continue;
                    }
                    if (srcN == 0) continue;
                    if (pending.empty()) {
                        pending.assign(src, src + srcN);
                        pendingOff = 0;
                    } else {
                        pending.insert(pending.end(), src, src + srcN);
                    }
                    flushPending();
                    if (!pending.empty() && pendingOff == 0 && pending.size() > kPendingLimit) {
                        // ffmpeg is still probing and the backlog is already large. Drop rather than block.
                        pending.clear();
                    }
                } else if (n == 0 && loopFile) {
                    if (lseek(tsFd, 0, SEEK_SET) < 0) break;
                } else if (n < 0 && errno == EOVERFLOW) {
                    continue;
                } else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                    break;
                }
            }
        }
        if (loopFile) std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }

    if (!ffmpegStarted) {
        if (inPipe[0] >= 0) ::close(inPipe[0]);
        if (videoPipe[1] >= 0) ::close(videoPipe[1]);
        if (audioPipe[1] >= 0) ::close(audioPipe[1]);
    }
    if (inPipe[1] >= 0) {
        ::close(inPipe[1]);
        inPipe[1] = -1;
    }
    playStop_ = true;
    pid_t live = ffmpegPid_.load();
    if (live > 0) {
        kill(live, SIGTERM);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
        bool reaped = false;
        while (std::chrono::steady_clock::now() < deadline) {
            if (waitpid(live, nullptr, WNOHANG) == live) {
                reaped = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (!reaped) {
            kill(live, SIGKILL);
            waitpid(live, nullptr, 0);
        }
        ffmpegPid_ = -1;
    }
    if (videoReader.joinable()) videoReader.join();
    if (audioReader.joinable()) audioReader.join();
    if (videoPipe[0] >= 0) ::close(videoPipe[0]);
    if (audioPipe[0] >= 0) ::close(audioPipe[0]);
    closeTs();
    playing_ = false;
#else
    (void)tsFd;
    (void)serviceId;
    (void)closeTsFd;
    (void)loopFile;
    playing_ = false;
#endif
}



#ifdef _WIN32
// Bounded playback diagnostics (v24).
// - configDir()/dvbt_playback_tv.log and dvbt_playback_radio.log each keep the LAST
//   playback of that kind, so TV and radio no longer erase each other.
// - configDir()/dvbt_playback_history.log appends every playback, bounded to ~256 KB
//   (older half dropped when the limit is exceeded).
// - configDir()/dvbt_playback.log is the most recent playback of either kind.
// - ffmpeg stderr is kept as complete lines with consecutive repeats collapsed
//   ("(repeated N times)"), the first 8 KB and the last 24 KB, so the decisive
//   final lines survive long runs of probe noise.
struct PlaybackDiag {
    std::mutex mu;
    std::ofstream out;
    std::filesystem::path kindPath;
    bool audioOnlyKind = false;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    std::atomic<uint64_t> tsRead{0};
    std::atomic<uint64_t> written{0};
    std::atomic<uint64_t> syncErrors{0};
    std::atomic<uint64_t> continuityErrors{0};
    std::atomic<uint64_t> frames{0};
    std::atomic<uint64_t> audioBytes{0};
    std::atomic<int64_t> firstFrameMs{-1};
    std::atomic<int64_t> firstAudioMs{-1};
    std::atomic<bool> audioPipeConnected{false};
    std::atomic<int> audioConnections{0};
    std::atomic<int> audioEmptyDisconnects{0};
    int lastCc[8192];

    // stderr line assembly
    std::string partial;
    std::string lastLine;
    uint64_t lastRepeat = 0;
    bool haveLast = false;
    std::string head;
    std::deque<std::string> tail;
    size_t tailBytes = 0;
    bool headFull = false;
    uint64_t droppedLines = 0;
    static constexpr size_t kHeadLimit = 8192;
    static constexpr size_t kTailLimit = 24576;

    PlaybackDiag() { for (auto& c : lastCc) c = -1; }

    int64_t elapsedMs() const {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    }
    void open(bool audioOnly) {
        std::lock_guard<std::mutex> lock(mu);
        audioOnlyKind = audioOnly;
        const auto dir = configDir();
        kindPath = dir / (audioOnly ? "dvbt_playback_radio.log" : "dvbt_playback_tv.log");
        out.close();
        out.open(kindPath, std::ios::trunc);
        t0 = std::chrono::steady_clock::now();
        const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
        char when[64]{};
        std::tm tmv{};
        localtime_s(&tmv, &now);
        std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", &tmv);
        if (out) out << "==== " << (audioOnly ? "radio" : "TV") << " playback started " << when << " (local time) ====\n";
    }
    void line(const std::string& text) {
        std::lock_guard<std::mutex> lock(mu);
        if (!out) return;
        out << "[+" << elapsedMs() << " ms] " << text << "\n";
        out.flush();
    }
    void emitLineLocked(std::string text) {
        if (!text.empty() && text.back() == '\r') text.pop_back();
        if (text.size() > 1000) text.resize(1000);
        if (haveLast && text == lastLine) { ++lastRepeat; return; }
        flushRepeatLocked();
        lastLine = std::move(text);
        haveLast = true;
        lastRepeat = 0;
    }
    void flushRepeatLocked() {
        if (!haveLast) return;
        std::string entry = "[ffmpeg] " + lastLine;
        if (lastRepeat > 0) entry += "   (repeated " + std::to_string(lastRepeat) + " more times)";
        entry += "\n";
        haveLast = false;
        lastRepeat = 0;
        if (!headFull) {
            if (head.size() + entry.size() <= kHeadLimit) { head += entry; return; }
            headFull = true;
        }
        tailBytes += entry.size();
        tail.push_back(std::move(entry));
        while (tailBytes > kTailLimit && !tail.empty()) {
            tailBytes -= tail.front().size();
            tail.pop_front();
            ++droppedLines;
        }
    }
    void stderrChunk(const char* data, size_t n) {
        std::lock_guard<std::mutex> lock(mu);
        for (size_t i = 0; i < n; ++i) {
            const char c = data[i];
            if (c == '\n') {
                emitLineLocked(partial);
                partial.clear();
            } else if (partial.size() < 4096) {
                partial.push_back(c);
            }
        }
    }
    // Writes the collected stderr, then copies this playback into dvbt_playback.log
    // and appends it to the bounded history.
    void finish() {
        std::lock_guard<std::mutex> lock(mu);
        if (!partial.empty()) { emitLineLocked(partial); partial.clear(); }
        flushRepeatLocked();
        if (out) {
            out << "---- ffmpeg stderr (first part) ----\n" << head;
            if (headFull || droppedLines > 0) {
                out << "---- [" << droppedLines << " middle stderr entries dropped] ----\n";
            }
            if (!tail.empty()) {
                out << "---- ffmpeg stderr (last part) ----\n";
                for (const auto& e : tail) out << e;
            }
            out << "---- end ffmpeg stderr ----\n";
            out.flush();
        }
        out.close();
        std::error_code ec;
        const auto dir = configDir();
        std::filesystem::copy_file(kindPath, dir / "dvbt_playback.log", std::filesystem::copy_options::overwrite_existing, ec);
        const auto hist = dir / "dvbt_playback_history.log";
        {
            std::ifstream in(kindPath, std::ios::binary);
            std::ofstream h(hist, std::ios::app | std::ios::binary);
            if (in && h) h << in.rdbuf();
            if (h) h << "\n";
        }
        const auto size = std::filesystem::file_size(hist, ec);
        if (!ec && size > 256 * 1024) {
            std::ifstream in(hist, std::ios::binary);
            std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            size_t cut = all.find("==== ", all.size() / 2);
            if (cut == std::string::npos) cut = all.size() / 2;
            std::ofstream o(hist, std::ios::trunc | std::ios::binary);
            o << "[older playback history dropped to keep this file bounded]\n" << all.substr(cut);
        }
    }
    std::vector<uint8_t> carry;
    bool aligned = false;

    void inspectTs(const uint8_t* data, size_t n) {
        carry.insert(carry.end(), data, data + n);
        size_t pos = 0;
        auto syncAt = [&](size_t i) {
            // sync byte here and at the next packet boundary, if available
            if (carry[i] != 0x47) return false;
            if (i + 188 < carry.size() && carry[i + 188] != 0x47) return false;
            return true;
        };
        while (pos < carry.size()) {
            if (!aligned) {
                size_t found = carry.size();
                for (size_t i = pos; i < carry.size(); ++i) {
                    if (syncAt(i)) { found = i; break; }
                }
                if (found == carry.size()) {
                    pos = carry.size();
                    break;
                }
                if (found > pos) syncErrors.fetch_add(1);
                pos = found;
                aligned = true;
            }
            if (carry.size() - pos < 188) break;
            const uint8_t* pkt = carry.data() + pos;
            if (pkt[0] != 0x47) {
                aligned = false;
                continue;
            }
            const int pid = ((pkt[1] & 0x1f) << 8) | pkt[2];
            const bool payload = (pkt[3] & 0x10) != 0;
            const int cc = pkt[3] & 0x0f;
            if (pkt[1] & 0x80) continuityErrors.fetch_add(1);  // transport error indicator
            if (pid != 0x1fff && payload) {
                const int prev = lastCc[pid];
                if (prev >= 0 && cc != ((prev + 1) & 0x0f) && cc != prev) continuityErrors.fetch_add(1);
                lastCc[pid] = cc;
            }
            pos += 188;
        }
        carry.erase(carry.begin(), carry.begin() + static_cast<std::ptrdiff_t>(pos));
        if (carry.size() > 188 * 4) carry.clear();
    }
    void summary(const char* when, DWORD exitCode) {
        char buf[512];
        std::snprintf(buf, sizeof(buf),
                      "%s: tsRead=%llu writtenToFfmpeg=%llu syncErrors=%llu continuityErrors=%llu frames=%llu audioBytes=%llu "
                      "firstFrameMs=%lld firstAudioMs=%lld audioPipeConnected=%d ffmpegExit=%lu%s",
                      when,
                      (unsigned long long)tsRead.load(), (unsigned long long)written.load(),
                      (unsigned long long)syncErrors.load(), (unsigned long long)continuityErrors.load(),
                      (unsigned long long)frames.load(), (unsigned long long)audioBytes.load(),
                      (long long)firstFrameMs.load(), (long long)firstAudioMs.load(),
                      audioPipeConnected.load() ? 1 : 0, (unsigned long)exitCode,
                      exitCode == STILL_ACTIVE ? " (still running)" : "");
        line(buf);
    }
};
#endif

#ifdef _WIN32
void DvbtEngine::decodeLoopWin(uint16_t serviceId, bool audioOnly) {
    PlaybackDiag diag;
    diag.open(audioOnly);
    auto setMessage = [&](const std::string& text) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.message = text;
    };

    const std::string ffmpegPath = winFindExecutable("ffmpeg.exe");
    if (ffmpegPath.empty()) {
        diag.line("ffmpeg.exe not found next to the application or on PATH");
        setMessage("Playback unavailable: bundled FFmpeg decoder (ffmpeg.exe) was not found.");
        std::vector<uint8_t> drain(188 * 64);
        while (!playStop_.load()) {
            if (usingUsbTuner_ && usbTuner_) usbTuner_->readTs(drain.data(), drain.size(), 100);
            else if (!usingUsbTuner_ && winTuner_) winTuner_->readTs(drain.data(), drain.size(), 100);
            else std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        playing_ = false;
        return;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE inRead = nullptr, inWrite = nullptr;
    HANDLE vidRead = nullptr, vidWrite = nullptr;
    if (!CreatePipe(&inRead, &inWrite, &sa, 512 * 1024) || !CreatePipe(&vidRead, &vidWrite, &sa, 512 * 1024)) {
        if (inRead) CloseHandle(inRead);
        if (inWrite) CloseHandle(inWrite);
        if (vidRead) CloseHandle(vidRead);
        if (vidWrite) CloseHandle(vidWrite);
        setMessage("Could not create ffmpeg pipes");
        playing_ = false;
        return;
    }
    SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(vidRead, HANDLE_FLAG_INHERIT, 0);

    static std::atomic<uint64_t> pipeSeq{0};
    const uint64_t seq = ++pipeSeq;
    wchar_t audioPipeName[128];
    std::swprintf(audioPipeName, 128, L"\\\\.\\pipe\\nesdr-dvbt-audio-%lu-%llu",
                  static_cast<unsigned long>(GetCurrentProcessId()), static_cast<unsigned long long>(seq));
    HANDLE audPipe = CreateNamedPipeW(audioPipeName, PIPE_ACCESS_INBOUND,
                                      PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, nullptr);
    if (audPipe == INVALID_HANDLE_VALUE) {
        CloseHandle(inRead);
        CloseHandle(inWrite);
        CloseHandle(vidRead);
        CloseHandle(vidWrite);
        setMessage("Could not create ffmpeg audio pipe");
        playing_ = false;
        return;
    }

    char mapV[64];
    char mapA[64];
    if (serviceId > 0) {
        std::snprintf(mapV, sizeof(mapV), "0:p:%u:v:0?", static_cast<unsigned>(serviceId));
        std::snprintf(mapA, sizeof(mapA), "0:p:%u:a:0?", static_cast<unsigned>(serviceId));
    } else {
        std::snprintf(mapV, sizeof(mapV), "0:v:0?");
        std::snprintf(mapA, sizeof(mapA), "0:a:0?");
    }

    auto toWide = [](const std::string& s) {
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring w(static_cast<size_t>(std::max(0, n)), L'\0');
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
        return w;
    };

    if (audioOnly) {
        std::lock_guard<std::mutex> lock(mu_);
        frame_.clear();
    }
    // -y: the audio output is a named pipe. Without -y, FFmpeg's overwrite check
    // (assert_file_overwrite -> avio_check, a "file" protocol path) reports
    // "File '\\\\.\\pipe\\...' already exists. Exiting." on real Windows and ffmpeg
    // quits before decoding (seen in the v23 radio playback log from Paul).
    // -nostdin: stdin is the TS pipe; without it ffmpeg's keyboard handler can read
    // (steal) TS bytes from stdin. -nostdin does not affect "-i pipe:0".
    std::wstring cmdLine = L"\"" + toWide(ffmpegPath) +
        L"\" -nostdin -y -hide_banner -loglevel error -probesize 3000000 -analyzeduration 3000000 -err_detect ignore_err "
        L"-f mpegts -i pipe:0";
    if (!audioOnly) {
        cmdLine += L" -map " + toWide(mapV) +
                   L" -vf scale=640:360,fps=25 -pix_fmt rgb24 -f rawvideo pipe:1";
    }
    cmdLine += L" -map " + toWide(mapA) +
               L" -ac 1 -ar 48000 -f f32le " + std::wstring(audioPipeName);

    HANDLE errRead = nullptr, errWrite = nullptr;
    if (!CreatePipe(&errRead, &errWrite, &sa, 64 * 1024)) {
        errRead = nullptr;
        errWrite = nullptr;
    } else {
        SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);
    }
    HANDLE nulOut = errWrite ? errWrite : CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = inRead;
    si.hStdOutput = vidWrite;
    si.hStdError = (nulOut != INVALID_HANDLE_VALUE) ? nulOut : vidWrite;

    {
        char narrow[160]{};
        WideCharToMultiByte(CP_UTF8, 0, audioPipeName, -1, narrow, sizeof(narrow) - 1, nullptr, nullptr);
        diag.line(std::string("audio pipe: ") + narrow);
    }
    // Test hook: lets a regression test connect to the audio pipe before ffmpeg starts.
    if (const char* delayEnv = std::getenv("NESDR_TEST_FFMPEG_DELAY_MS")) {
        const int delayMs = std::atoi(delayEnv);
        for (int waited = 0; delayMs > 0 && delayMs <= 10000 && waited < delayMs && !playStop_.load(); waited += 20) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    }

    if (playStop_.load() && std::getenv("NESDR_TEST_FFMPEG_DELAY_MS")) {
        CloseHandle(inRead);
        CloseHandle(inWrite);
        CloseHandle(vidRead);
        CloseHandle(vidWrite);
        if (errRead) CloseHandle(errRead);
        if (errWrite) CloseHandle(errWrite);
        CloseHandle(audPipe);
        diag.line("playback stopped before ffmpeg was started");
        diag.finish();
        playing_ = false;
        return;
    }

    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmdBuf(cmdLine.begin(), cmdLine.end());
    cmdBuf.push_back(L'\0');
    const BOOL ok = CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    const DWORD createErr = ok ? 0 : GetLastError();
    if (errRead) {
        // keep errRead for the reader thread
    }

    CloseHandle(inRead);
    CloseHandle(vidWrite);
    if (nulOut != INVALID_HANDLE_VALUE) CloseHandle(nulOut);

    if (!ok) {
        if (errRead) CloseHandle(errRead);
        CloseHandle(inWrite);
        CloseHandle(vidRead);
        CloseHandle(audPipe);
        diag.line("CreateProcessW failed, error " + std::to_string(createErr) + " path=" + ffmpegPath);
        setMessage("Could not start ffmpeg.exe (Windows error " + std::to_string(createErr) + ")");
        playing_ = false;
        return;
    }
    CloseHandle(pi.hThread);
    winFfmpegProc_.store(pi.hProcess);
    {
        const int len = WideCharToMultiByte(CP_UTF8, 0, cmdLine.c_str(), -1, nullptr, 0, nullptr, nullptr);
        std::string cmdUtf8(static_cast<size_t>(std::max(0, len)), '\0');
        if (len > 0) WideCharToMultiByte(CP_UTF8, 0, cmdLine.c_str(), -1, cmdUtf8.data(), len, nullptr, nullptr);
        if (!cmdUtf8.empty() && cmdUtf8.back() == '\0') cmdUtf8.pop_back();
        diag.line(std::string("playback start service=") + std::to_string(serviceId) + (audioOnly ? " audioOnly=1" : " audioOnly=0") +
                  " ffmpeg=" + ffmpegPath + " pid=" + std::to_string(pi.dwProcessId));
        diag.line("ffmpeg command: " + cmdUtf8);
    }

    std::thread stderrReader([errRead, &diag] {
        if (!errRead) return;
        char buf[2048];
        DWORD n = 0;
        while (ReadFile(errRead, buf, sizeof(buf), &n, nullptr) && n > 0) {
            diag.stderrChunk(buf, n);
        }
    });

    std::thread videoReader([this, vidRead, &diag] {
        const size_t frameBytes = static_cast<size_t>(frameW_) * static_cast<size_t>(frameH_) * 3u;
        std::vector<uint8_t> frame(frameBytes);
        size_t got = 0;
        while (!playStop_.load()) {
            DWORD n = 0;
            if (!ReadFile(vidRead, frame.data() + got, static_cast<DWORD>(frameBytes - got), &n, nullptr) || n == 0) break;
            got += n;
            if (got == frameBytes) {
                {
                    std::lock_guard<std::mutex> lock(mu_);
                    frame_ = frame;
                    frameSeq_++;
                }
                if (diag.frames.fetch_add(1) == 0) diag.firstFrameMs = diag.elapsedMs();
                got = 0;
            }
        }
    });

    // Audio pipe server. The pipe has one instance. If a client connects and
    // disconnects without sending audio (for example an existence probe), the
    // server disconnects that client and accepts again until playback stops.
    // All waits are overlapped and polled every 100 ms against playStop_, so
    // shutdown never blocks on a client that never arrives or never sends.
    std::thread audioReader([this, audPipe, &diag] {
        HANDLE ev = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!ev) {
            diag.line("audio pipe: could not create wait event");
            return;
        }
        auto waitOverlapped = [&](OVERLAPPED& ov, DWORD& transferred) -> bool {
            // returns true if the operation completed, false if stopped/failed
            for (;;) {
                const DWORD w = WaitForSingleObject(ev, 100);
                if (w == WAIT_OBJECT_0) {
                    return GetOverlappedResult(audPipe, &ov, &transferred, FALSE) ? true : false;
                }
                if (playStop_.load()) {
                    CancelIoEx(audPipe, &ov);
                    GetOverlappedResult(audPipe, &ov, &transferred, TRUE);
                    return false;
                }
            }
        };
        float pcm[1024];
        uint8_t hold[sizeof(float)]{};
        size_t held = 0;
        int consecutiveFailures = 0;
        while (!playStop_.load()) {
            OVERLAPPED ov{};
            ov.hEvent = ev;
            ResetEvent(ev);
            bool connected = false;
            if (ConnectNamedPipe(audPipe, &ov)) {
                connected = true;
            } else {
                const DWORD err = GetLastError();
                if (err == ERROR_PIPE_CONNECTED) connected = true;
                else if (err == ERROR_IO_PENDING) {
                    DWORD transferred = 0;
                    connected = waitOverlapped(ov, transferred);
                    if (!connected && playStop_.load()) break;
                } else if (err == ERROR_NO_DATA) {
                    // A client connected and closed before the server accepted it.
                    diag.audioEmptyDisconnects.fetch_add(1);
                    diag.line("audio pipe: a client connected and closed before being accepted; accepting again");
                    DisconnectNamedPipe(audPipe);
                    continue;
                } else if (err == ERROR_OPERATION_ABORTED && playStop_.load()) {
                    break;  // cancelled by shutdown
                } else {
                    diag.line("audio pipe: ConnectNamedPipe failed, error " + std::to_string(err));
                    if (++consecutiveFailures > 50) break;
                    // no busy loop on repeated failures
                    for (int i = 0; i < 5 && !playStop_.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    continue;
                }
            }
            if (!connected) {
                if (playStop_.load()) break;
                DisconnectNamedPipe(audPipe);
                continue;
            }
            consecutiveFailures = 0;
            const int connNo = diag.audioConnections.fetch_add(1) + 1;
            diag.audioPipeConnected = true;
            diag.line("audio pipe: client " + std::to_string(connNo) + " connected");
            uint64_t clientBytes = 0;
            bool stopped = false;
            while (!playStop_.load()) {
                uint8_t raw[sizeof(pcm)];
                DWORD n = 0;
                OVERLAPPED rov{};
                rov.hEvent = ev;
                ResetEvent(ev);
                bool ok;
                if (ReadFile(audPipe, raw, sizeof(raw), &n, &rov)) {
                    ok = n > 0;
                } else {
                    const DWORD err = GetLastError();
                    if (err == ERROR_IO_PENDING) {
                        ok = waitOverlapped(rov, n) && n > 0;
                        if (!ok && playStop_.load()) { stopped = true; break; }
                    } else {
                        ok = false;
                    }
                }
                if (!ok) break;  // client closed or broke the pipe
                clientBytes += n;
                if (diag.audioBytes.fetch_add(n) == 0) diag.firstAudioMs = diag.elapsedMs();
                size_t offset = 0;
                if (held > 0) {
                    while (held < sizeof(float) && offset < n) hold[held++] = raw[offset++];
                    if (held == sizeof(float)) {
                        float sample = 0.0f;
                        std::memcpy(&sample, hold, sizeof(float));
                        audio_.write(&sample, 1);
                        held = 0;
                    }
                }
                const size_t bytes = n - offset;
                const size_t samples = bytes / sizeof(float);
                if (samples > 0) {
                    std::memcpy(pcm, raw + offset, samples * sizeof(float));
                    audio_.write(pcm, samples);
                }
                const size_t rem = bytes % sizeof(float);
                if (rem > 0) {
                    std::memcpy(hold, raw + offset + samples * sizeof(float), rem);
                    held = rem;
                }
            }
            held = 0;
            DisconnectNamedPipe(audPipe);
            if (stopped || playStop_.load()) break;
            if (clientBytes == 0) {
                diag.audioEmptyDisconnects.fetch_add(1);
                diag.line("audio pipe: client " + std::to_string(connNo) + " disconnected without sending audio; accepting again");
            } else {
                diag.line("audio pipe: client " + std::to_string(connNo) + " closed after " + std::to_string(clientBytes) + " bytes; accepting again");
            }
        }
        CancelIoEx(audPipe, nullptr);
        CloseHandle(ev);
    });

    bool watchdogFired = false;
    bool ffmpegExitedAlone = false;
    bool feedBroken = false;
    int64_t lastSummaryMs = 0;
    std::vector<uint8_t> tsBuf(188 * 128);
    const bool fromFile = pipePlayback_.load() && !winPlaybackFile_.empty();
    std::ifstream fileIn;
    if (fromFile) fileIn.open(winPlaybackFile_, std::ios::binary);
    while (!playStop_.load()) {
        {
            // Notice promptly when ffmpeg quits on its own (for example it refused
            // its output), even while no TS data is arriving.
            DWORD code = STILL_ACTIVE;
            if (GetExitCodeProcess(pi.hProcess, &code) && code != STILL_ACTIVE) {
                ffmpegExitedAlone = true;
                diag.line("ffmpeg exited by itself, exit code " + std::to_string(code));
                break;
            }
        }
        size_t n = 0;
        if (fromFile) {
            if (!fileIn) {
                if (!fileIn.eof()) break;
                fileIn.clear();
                fileIn.seekg(0);
            }
            fileIn.read(reinterpret_cast<char*>(tsBuf.data()), static_cast<std::streamsize>(tsBuf.size()));
            n = static_cast<size_t>(fileIn.gcount());
            if (n == 0) {
                fileIn.clear();
                fileIn.seekg(0);
                continue;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(8));
        } else {
        if (usingUsbTuner_ ? !usbTuner_ : !winTuner_) break;
        n = usingUsbTuner_ ? usbTuner_->readTs(tsBuf.data(), tsBuf.size(), 50)
                                        : winTuner_->readTs(tsBuf.data(), tsBuf.size(), 50);
        if (n == 0) continue;
        }
        diag.tsRead.fetch_add(n);
        diag.inspectTs(tsBuf.data(), n);
        size_t writtenTotal = 0;
        while (writtenTotal < n && !playStop_.load()) {
            DWORD written = 0;
            if (!WriteFile(inWrite, tsBuf.data() + writtenTotal, static_cast<DWORD>(n - writtenTotal), &written, nullptr) || written == 0) {
                feedBroken = true;
                break;
            }
            writtenTotal += written;
        }
        diag.written.fetch_add(writtenTotal);
        if (feedBroken) {
            DWORD code = STILL_ACTIVE;
            WaitForSingleObject(pi.hProcess, 300);
            if (GetExitCodeProcess(pi.hProcess, &code) && code != STILL_ACTIVE) {
                ffmpegExitedAlone = true;
                diag.line("transport-stream pipe to ffmpeg broke; ffmpeg exit code " + std::to_string(code));
            } else {
                diag.line("transport-stream pipe to ffmpeg broke while ffmpeg was still running");
            }
            break;
        }
        const int64_t elapsed = diag.elapsedMs();
        if (!watchdogFired && elapsed >= 6000 && diag.frames.load() == 0 && diag.audioBytes.load() == 0) {
            watchdogFired = true;
            DWORD code = STILL_ACTIVE;
            GetExitCodeProcess(pi.hProcess, &code);
            diag.summary("no decoded output after 6 s", code);
            std::string msg;
            if (diag.tsRead.load() == 0) {
                msg = "No TV data is arriving from the dongle, so nothing can be decoded.";
            } else if (diag.written.load() == 0) {
                msg = "TV data arrived but could not be sent to the decoder.";
            } else if (code != STILL_ACTIVE) {
                msg = "The video/audio decoder stopped before producing picture or sound (exit code " + std::to_string(code) + "). See dvbt_playback.log.";
            } else {
                msg = "TV data is reaching the decoder, but no picture or sound has been decoded. See dvbt_playback.log.";
            }
            setMessage(msg);
        } else if (watchdogFired && (diag.frames.load() > 0 || diag.audioBytes.load() > 0)) {
            watchdogFired = false;
            std::lock_guard<std::mutex> lock(mu_);
            if (status_.message.rfind("No TV data", 0) == 0 || status_.message.rfind("TV data", 0) == 0 ||
                status_.message.rfind("The video/audio decoder", 0) == 0) {
                status_.message = "Playing " + status_.playingName;
            }
        }
        if (elapsed - lastSummaryMs >= 2000) {
            lastSummaryMs = elapsed;
            DWORD code = STILL_ACTIVE;
            GetExitCodeProcess(pi.hProcess, &code);
            diag.summary("progress", code);
        }
    }

    const bool stoppedByUser = playStop_.load();
    // Record ffmpeg's own exit code before anything terminates it.
    DWORD exitCode = STILL_ACTIVE;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    if (exitCode != STILL_ACTIVE && !stoppedByUser) ffmpegExitedAlone = true;
    const bool terminatedByUs = exitCode == STILL_ACTIVE;
    CloseHandle(inWrite);
    if (terminatedByUs) TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 2000);

    winFfmpegProc_.store(nullptr);
    if (pi.hProcess) CloseHandle(pi.hProcess);

    // Readers may be blocked in overlapped waits; they poll playStop_ every 100 ms.
    playStop_ = true;
    CancelIoEx(audPipe, nullptr);
    if (videoReader.joinable()) videoReader.join();
    if (audioReader.joinable()) audioReader.join();
    if (stderrReader.joinable()) stderrReader.join();
    DisconnectNamedPipe(audPipe);
    CloseHandle(audPipe);
    CloseHandle(vidRead);
    if (errRead) CloseHandle(errRead);
    diag.line(std::string("audio pipe clients=") + std::to_string(diag.audioConnections.load()) +
              " emptyDisconnects=" + std::to_string(diag.audioEmptyDisconnects.load()));
    if (terminatedByUs) {
        diag.line(stoppedByUser ? "ffmpeg was stopped by the application" : "ffmpeg was still running and was stopped by the application");
    }
    diag.summary("playback end", exitCode);
    diag.finish();
    if (!stoppedByUser && (ffmpegExitedAlone || feedBroken)) {
        std::string msg = "The video/audio decoder stopped";
        if (exitCode != STILL_ACTIVE) msg += " (exit code " + std::to_string(exitCode) + ")";
        msg += ". See " + std::string(audioOnly ? "dvbt_playback_radio.log" : "dvbt_playback_tv.log") + ".";
        setMessage(msg);
    }
    playing_ = false;
}
#endif

}  // namespace nesdr
