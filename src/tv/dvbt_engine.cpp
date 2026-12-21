#include "tv/dvbt_engine.hpp"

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

#ifdef __linux__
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
}

DvbtEngine::~DvbtEngine() { leave(); }

void DvbtEngine::setStorePath(std::filesystem::path path) { storePath_ = std::move(path); }

bool DvbtEngine::frontendReady() const {
#ifdef __linux__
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
    if (!frontendReady()) {
        std::lock_guard<std::mutex> lock(mu_);
        status_.message = "Pop Out needs a live DVB-T transport stream";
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
    std::vector<DvbtRfChannel> sweep;
    for (const auto& ch : dvbtChannelTable()) {
        if (!includeVhf && ch.vhf) continue;
        sweep.push_back(ch);
    }
    std::vector<DvbtService> found;
    for (size_t i = 0; i < sweep.size() && scanning_.load(); ++i) {
        const auto& ch = sweep[i];
        bool locked = false;
        std::string names;
        {
            std::lock_guard<std::mutex> lock(mu_);
            status_.channel = ch.channel;
            status_.frequencyHz = ch.centerHz;
        }
        std::vector<DvbtService> mux;
        locked = tuneHardware(ch, true) && collectSi(2500, mux);
        if (locked) {
            for (const auto& svc : mux) {
                if (!names.empty()) names += ", ";
                names += svc.name;
                found.push_back(svc);
            }
        }
        char line[192];
        std::snprintf(line, sizeof(line), "Ch %d — %.0f MHz — %s%s", ch.channel, ch.centerHz / 1e6,
                      locked ? "Locked" : "no lock", names.empty() ? "" : (": " + names).c_str());
        std::lock_guard<std::mutex> lock(mu_);
        status_.channel = ch.channel;
        status_.frequencyHz = ch.centerHz;
        status_.locked = locked;
        status_.hasLock = locked;
        status_.scanProgress = static_cast<float>(i + 1) / static_cast<float>(sweep.size());
        status_.scanLine = line;
        status_.snrDb = locked ? 22.0f : 4.0f;
        status_.signalDb = locked ? -40.0f : -78.0f;
        status_.message = line;
    }
    const bool stopped = !scanning_.load();
    commitScanResults(std::move(found));
    scanning_ = false;
    std::lock_guard<std::mutex> lock(mu_);
    status_.scanning = false;
    status_.scanProgress = 1.0f;
    if (services_.empty()) status_.message = stopped ? "Scan stopped with no channels" : "Scan complete with no channels";
    else if (stopped) status_.message = "Scan stopped";
    else status_.message = "Scan complete";
}

bool DvbtEngine::tuneHardware(const DvbtRfChannel& ch, bool forScan) {
#ifdef __linux__
    {
        std::lock_guard<std::mutex> lock(hwMu_);
        closeHardwareLocked();
        const std::string frontendPath = dvbtFrontendPath();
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
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1800);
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
#else
    (void)ch;
    (void)forScan;
    return false;
#endif
}

bool DvbtEngine::readHardwareStats(DvbtStatus& st) {
#ifdef __linux__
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
#else
    (void)st;
    return false;
#endif
}

void DvbtEngine::closeHardwareLocked() {
#ifdef __linux__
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
#endif
}

void DvbtEngine::closeHardware() {
#ifdef __linux__
    std::lock_guard<std::mutex> lock(hwMu_);
    closeHardwareLocked();
#endif
}

bool DvbtEngine::collectSi(int dwellMs, std::vector<DvbtService>& found) {
#ifdef __linux__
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
        if (!playStop_.load()) status_.message = "Could not lock the multiplex";
        playing_ = false;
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
    if (!makePipe(inPipe) || !makePipe(videoPipe) || !makePipe(audioPipe)) {
        setMessage("Could not create ffmpeg pipes");
        playing_ = false;
        closeTs();
        return;
    }

    const pid_t pid = fork();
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
        return;
    }
    if (pid == 0) {
        std::signal(SIGPIPE, SIG_IGN);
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
        execlp("ffmpeg", "ffmpeg", "-hide_banner", "-loglevel", "error", "-probesize", "3000000", "-analyzeduration",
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

    const int inFlags = fcntl(inPipe[1], F_GETFL, 0);
    if (inFlags >= 0) fcntl(inPipe[1], F_SETFL, inFlags | O_NONBLOCK);
    const int tsFlags = fcntl(tsFd, F_GETFL, 0);
    if (tsFlags >= 0) fcntl(tsFd, F_SETFL, tsFlags | O_NONBLOCK);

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
        const pid_t waited = waitpid(pid, &status, WNOHANG);
        if (waited == pid) {
            ffmpegPid_ = -1;
            if (WIFEXITED(status) && WEXITSTATUS(status) != 0) {
                setMessage("ffmpeg exited while decoding the transport stream");
            } else if (WIFSIGNALED(status)) {
                setMessage("ffmpeg stopped while decoding the transport stream");
            }
            playing_ = false;
            break;
        }

        pollfd fds[2]{};
        fds[0].fd = tsFd;
        fds[0].events = POLLIN;
        fds[1].fd = inPipe[1];
        fds[1].events = POLLOUT;
        const int ready = poll(fds, pendingOff < pending.size() ? 2 : 1, 20);
        if (ready < 0 && errno != EINTR) break;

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

        if (pendingOff < pending.size()) flushPending();
        if (pipeBroken || playStop_.load()) break;

        const bool canQueue = pending.empty() || (pendingOff == 0 && pending.size() < kPendingLimit);
        if (canQueue && (fds[0].revents & (POLLIN | POLLHUP | POLLERR))) {
            const ssize_t n = ::read(tsFd, ts.data(), ts.size());
            if (n > 0) {
                if (pending.empty()) {
                    pending.assign(ts.begin(), ts.begin() + n);
                    pendingOff = 0;
                } else {
                    pending.insert(pending.end(), ts.begin(), ts.begin() + n);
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
        if (loopFile) std::this_thread::sleep_for(std::chrono::milliseconds(4));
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

}  // namespace nesdr
