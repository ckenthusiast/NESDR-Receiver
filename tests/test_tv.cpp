#include "test_api.hpp"

#include "tv/analog_tv.hpp"
#include "tv/dvb_paths.hpp"
#include "tv/dvbt_engine.hpp"
#include "tv/mpeg_ts.hpp"
#include "tv/tv_play_retry.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <csignal>
#endif

namespace {

void appendCrc(std::vector<uint8_t>& section) {
    const uint32_t crc = nesdr::MpegTsParser::crc32Mpeg(section.data(), section.size());
    section.push_back(static_cast<uint8_t>((crc >> 24) & 0xFF));
    section.push_back(static_cast<uint8_t>((crc >> 16) & 0xFF));
    section.push_back(static_cast<uint8_t>((crc >> 8) & 0xFF));
    section.push_back(static_cast<uint8_t>(crc & 0xFF));
}

std::vector<uint8_t> makePacket(uint16_t pid, bool pusi, const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> packet(188, 0xFF);
    packet[0] = 0x47;
    packet[1] = static_cast<uint8_t>((pusi ? 0x40 : 0x00) | ((pid >> 8) & 0x1F));
    packet[2] = static_cast<uint8_t>(pid & 0xFF);
    packet[3] = 0x10;
    const size_t room = 184;
    const size_t n = std::min(room, payload.size());
    std::copy(payload.begin(), payload.begin() + static_cast<std::ptrdiff_t>(n), packet.begin() + 4);
    return packet;
}

std::vector<uint8_t> patSection() {
    std::vector<uint8_t> s = {0x00, 0xB0, 0x11, 0x00, 0x01, 0xC1, 0x00, 0x00, 0x00, 0x01, 0xE1, 0x00};
    // section length covers bytes after the length field, including CRC.
    s[1] = 0xB0;
    s[2] = 0x0D;
    appendCrc(s);
    return s;
}

std::vector<uint8_t> pmtSection() {
    // program 1, PCR 0x0100, MPEG-2 video PID 0x0100, MPEG audio PID 0x0101
    std::vector<uint8_t> s = {0x02, 0xB0, 0x17, 0x00, 0x01, 0xC1, 0x00, 0x00, 0xE1, 0x00, 0xF0, 0x00,
                              0x02, 0xE1, 0x00, 0xF0, 0x00, 0x03, 0xE1, 0x01, 0xF0, 0x00};
    appendCrc(s);
    return s;
}

std::vector<uint8_t> nitSection() {
    // NIT actual: one transport stream, logical-channel descriptor 0x83,
    // service 1 -> LCN 1.
    std::vector<uint8_t> s = {0x40, 0xB0, 0x19, 0x00, 0x01, 0xC1, 0x00, 0x00, 0xF0, 0x00, 0xF0, 0x0C,
                              0x00, 0x01, 0x00, 0x02, 0xF0, 0x06, 0x83, 0x04, 0x00, 0x01, 0x80, 0x01};
    appendCrc(s);
    return s;
}

std::vector<uint8_t> sdtSection() {
    // service 1, descriptor 0x48, provider "BBC", name "BBC One" with charset prefix 0x15
    const uint8_t provider[] = {'B', 'B', 'C'};
    const uint8_t name[] = {0x15, 'B', 'B', 'C', ' ', 'O', 'n', 'e'};
    std::vector<uint8_t> desc;
    desc.push_back(0x48);
    desc.push_back(static_cast<uint8_t>(1 + 1 + sizeof(provider) + 1 + sizeof(name)));
    desc.push_back(0x01);
    desc.push_back(static_cast<uint8_t>(sizeof(provider)));
    desc.insert(desc.end(), provider, provider + sizeof(provider));
    desc.push_back(static_cast<uint8_t>(sizeof(name)));
    desc.insert(desc.end(), name, name + sizeof(name));

    std::vector<uint8_t> s = {0x42, 0xF0, 0x00, 0x00, 0x01, 0xC1, 0x00, 0x00, 0xFF, 0x00, 0x01};
    s.push_back(0x00);
    s.push_back(0x01);
    s.push_back(0xFC);
    s.push_back(static_cast<uint8_t>(0xF0 | ((desc.size() >> 8) & 0x0F)));
    s.push_back(static_cast<uint8_t>(desc.size() & 0xFF));
    s.insert(s.end(), desc.begin(), desc.end());
    const int sectionLength = static_cast<int>(s.size() - 3 + 4);
    s[1] = static_cast<uint8_t>(0xF0 | ((sectionLength >> 8) & 0x0F));
    s[2] = static_cast<uint8_t>(sectionLength & 0xFF);
    appendCrc(s);
    return s;
}

std::vector<uint8_t> withPointer(const std::vector<uint8_t>& section) {
    std::vector<uint8_t> payload;
    payload.push_back(0x00);
    payload.insert(payload.end(), section.begin(), section.end());
    return payload;
}

}  // namespace

void test_tv() {
    using namespace nesdr;

    const DvbtRfChannel* ch21 = findDvbtChannel(21);
    const DvbtRfChannel* ch60 = findDvbtChannel(60);
    const DvbtRfChannel* ch5 = findDvbtChannel(5);
    const DvbtRfChannel* ch12 = findDvbtChannel(12);
    check(ch21 && ch21->centerHz == 474000000.0 && ch21->bandwidthHz == 8000000, "DVB-T Ch 21 is 474 MHz");
    check(ch60 && ch60->centerHz == 786000000.0, "DVB-T Ch 60 is 786 MHz");
    check(ch5 && ch5->centerHz == 177500000.0 && ch5->bandwidthHz == 7000000 && ch5->vhf, "DVB-T VHF Ch 5 is 177.5 MHz");
    check(ch12 && ch12->centerHz == 226500000.0, "DVB-T VHF Ch 12 is 226.5 MHz");
    check(findDvbtChannel(25) && findDvbtChannel(25)->centerHz == 506000000.0, "DVB-T Ch 25 is 506 MHz");

    MpegTsParser parser;
    auto pat = makePacket(0x0000, true, withPointer(patSection()));
    auto pmt = makePacket(0x0100, true, withPointer(pmtSection()));
    auto sdt = makePacket(0x0011, true, withPointer(sdtSection()));
    parser.push(pat.data(), pat.size());
    parser.push(pmt.data(), pmt.size());
    parser.push(sdt.data(), sdt.size());
    check(parser.havePat(), "PAT section parses");
    check(parser.haveSdt(), "SDT section parses");
    bool found = false;
    for (const auto& svc : parser.services()) {
        if (svc.programNumber != 1) continue;
        found = true;
        check(svc.pmtPid == 0x0100, "PAT maps program 1 to PMT PID 0x0100");
        check(svc.videoPid == 0x0100 && svc.videoType == 0x02, "PMT lists MPEG-2 video PID");
        check(svc.audioPid == 0x0101 && svc.audioType == 0x03, "PMT lists MPEG audio PID");
        check(svc.name == "BBC One", "SDT extracts the Freeview channel name");
        check(svc.provider == "BBC", "SDT extracts the provider name");
    }
    check(found, "parsed multiplex contains program 1");

    auto bad = pat;
    bad[20] ^= 0xFF;
    MpegTsParser reject;
    reject.push(bad.data(), bad.size());
    check(!reject.havePat(), "PAT with a bad CRC is rejected");

    MpegTsParser nitParser;
    auto nit = makePacket(0x0010, true, withPointer(nitSection()));
    nitParser.push(pat.data(), pat.size());
    nitParser.push(pmt.data(), pmt.size());
    nitParser.push(sdt.data(), sdt.size());
    check(!nitParser.haveNit(), "NIT is absent until PID 0x10 is fed");
    nitParser.push(nit.data(), nit.size());
    check(nitParser.haveNit(), "NIT on PID 0x10 is accepted and parsed");
    bool sawLcn = false;
    for (const auto& svc : nitParser.services()) {
        if (svc.programNumber != 1) continue;
        sawLcn = true;
        check(svc.lcn == 1, "NIT logical channel descriptor sets LCN 1");
    }
    check(sawLcn, "NIT LCN is attached to service 1");

    MpegTsParser ignored;
    auto other = makePacket(0x0012, true, withPointer(nitSection()));
    ignored.push(other.data(), other.size());
    check(!ignored.haveNit(), "a NIT-shaped section on an unrelated PID is ignored");

    DvbtEngine flags;
    flags.stopPlayback();
    check(flags.lockWaitCancelled(false), "playback lock wait stops after stopPlayback");
    flags.armScanFlagsForTest();
    check(!flags.lockWaitCancelled(true), "scan lock wait continues after stopPlayback");
    check(!flags.lockWaitCancelled(false), "startScan clears the playback stop flag");
    flags.stopScan();
    check(flags.lockWaitCancelled(true), "stop scan cancels the scan lock wait");

    const auto dir = std::filesystem::temp_directory_path() / "nesdr-tv-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto store = dir / "dvbt_channels.json";
    {
        std::ofstream out(store);
        out << "{\n  \"channels\": [\n"
               "    {\"channel\": 21, \"frequency_hz\": 474000000, \"service_id\": 4222, "
               "\"video_pid\": 101, \"audio_pid\": 102, \"name\": \"BBC ONE Wales\", "
               "\"provider\": \"BBC\", \"multiplex\": \"PSB1\"}\n  ]\n}\n";
    }
    const auto before = std::filesystem::file_size(store);
    DvbtEngine dvbt;
    dvbt.setStorePath(store);
    check(dvbt.enter(), "DVB-T starts without inventing channels");
    check(dvbt.loadChannels(), "saved Freeview channels load");
    check(dvbt.services().size() == 1 && dvbt.services().front().name == "BBC ONE Wales",
          "loaded channel list keeps the real Freeview service");
    if (dvbtFrontendPresent()) {
        // Percy and other hosts with the dongle already in DVB mode must not fail
        // the no-frontend guard. Leave the live frontend alone.
        check(true, "live DVB frontend present; no-frontend scan guard skipped");
    } else {
        dvbt.startScan(false);
        check(!dvbt.status().scanning, "scan without a DVB frontend does not start");
    }
    check(std::filesystem::file_size(store) == before, "scan without hardware leaves dvbt_channels.json unchanged");
    {
        std::ifstream in(store);
        std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(json.find("BBC ONE Wales") != std::string::npos && json.find("4222") != std::string::npos,
              "saved Freeview channels survive a scan attempt with no frontend");
        check(json.find("PSB1 BBC A") == std::string::npos, "channel file is not replaced with retired fake multiplexes");
    }
    check(!dvbt.play("BBC ONE Wales"), "playback without a DVB frontend does not start");
    check(dvbt.saveChannels(), "DVB-T channel list saves");
    DvbtEngine loaded;
    loaded.setStorePath(store);
    check(loaded.loadChannels(), "DVB-T channel list loads");
    check(loaded.services().size() == 1, "DVB-T channel JSON round-trip keeps the real service");

    dvbt.commitScanResults({});
    check(dvbt.services().size() == 1 && dvbt.services().front().name == "BBC ONE Wales",
          "a scan that finds 0 channels keeps the saved Freeview list");
    {
        std::ifstream in(store);
        std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(json.find("BBC ONE Wales") != std::string::npos, "a zero-channel scan does not overwrite dvbt_channels.json");
    }
    dvbt.armScanFlagsForTest();
    dvbt.commitScanResults({});
    dvbt.stopScan();
    check(dvbt.services().size() == 1 && dvbt.services().front().serviceId == 4222,
          "stopping a scan with 0 channels keeps the saved Freeview list");

    const auto seedDir = dir / "seed";
    std::filesystem::create_directories(seedDir);
    const auto emptyStore = seedDir / "dvbt_channels.json";
    {
        std::ofstream out(emptyStore);
        out << "{\n  \"channels\": []\n}\n";
    }
    {
        std::ofstream out(seedDir / "quick_list.json");
        out << "{\n  \"entries\": [\n"
               "    {\"type\": \"DVB-T\", \"name\": \"BBC ONE Wales\", \"channel\": \"PSB1\", "
               "\"frequency_hz\": 474000000, \"service_id\": 4222, \"video_pid\": 101, "
               "\"audio_pid\": 102, \"lcn\": 1},\n"
               "    {\"type\": \"DAB+\", \"name\": \"Jazz FM\", \"channel\": \"11A\", "
               "\"frequency_hz\": 216928000, \"service_id\": 51927}\n"
               "  ]\n}\n";
    }
    DvbtEngine seeded;
    seeded.setStorePath(emptyStore);
    check(seeded.enter(), "DVB-T opens with an empty channel file");
    check(seeded.services().size() == 1 && seeded.services().front().name == "BBC ONE Wales",
          "empty dvbt_channels.json is seeded from DVB-T quick-list entries");
    check(seeded.services().front().channel == 21 && seeded.services().front().videoPid == 101 &&
              seeded.services().front().audioPid == 102 && seeded.services().front().lcn == 1,
          "seeded Freeview rows keep mux channel, PIDs, and LCN");
    {
        std::ifstream in(emptyStore);
        std::string json((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        check(json.find("BBC ONE Wales") != std::string::npos && json.find("4222") != std::string::npos,
              "seeded Freeview channels are written back to dvbt_channels.json");
        check(json.find("Jazz FM") == std::string::npos, "DAB quick-list rows are not imported as Freeview channels");
    }
    seeded.leave();
    dvbt.leave();

    TvPlayRetry retry;
    retry.arm("BBC ONE Wales");
    check(retry.takeIfReady(false, true).empty() && retry.pending == "BBC ONE Wales",
          "TV autoplay stays pending while the DVB switch is running");
    check(retry.takeIfReady(false, false).empty() && retry.pending == "BBC ONE Wales",
          "TV autoplay stays pending until the frontend exists");
    check(retry.takeIfReady(true, false) == "BBC ONE Wales" && retry.pending.empty(),
          "TV autoplay retries the pending channel once the frontend is ready");
    retry.arm("BBC ONE Wales");
    retry.clear();
    check(retry.pending.empty() && retry.takeIfReady(true, false).empty(),
          "choosing another TV channel or leaving TV clears the pending autoplay");

    AnalogTvDecoder pal;
    AnalogTvControls palCfg;
    palCfg.standard = AnalogStandard::Pal;
    pal.configure(2.4e6, palCfg);
    pal.reset();
    std::vector<Complex> iq;
    bool palFrame = false;
    for (int i = 0; i < 40; ++i) {
        synthesizePalIq(iq, 2.4e6, 16, static_cast<float>(i), i * 16);
        if (pal.process(iq.data(), iq.size())) palFrame = true;
    }
    check(palFrame, "PAL decoder completes a raster");
    check(pal.width() == 320 && pal.height() == 288, "PAL raster is 320x288");
    check(pal.rgb().size() == 320u * 288u * 3u, "PAL raster has RGB pixels");
    int varied = 0;
    for (size_t i = 3; i < pal.rgb().size(); i += 3) {
        if (pal.rgb()[i] != pal.rgb()[0]) varied++;
    }
    check(varied > 100, "PAL raster contains picture detail");

    AnalogTvDecoder ntsc;
    AnalogTvControls ntscCfg;
    ntscCfg.standard = AnalogStandard::Ntsc;
    ntsc.configure(2.4e6, ntscCfg);
    ntsc.reset();
    bool ntscFrame = false;
    for (int i = 0; i < 40; ++i) {
        synthesizePalIq(iq, 2.4e6, 16, static_cast<float>(i), i * 16);
        if (ntsc.process(iq.data(), iq.size())) ntscFrame = true;
    }
    check(ntscFrame, "NTSC decoder completes a raster");
    check(ntsc.width() == 320 && ntsc.height() == 240, "NTSC raster is 320x240");
    check(ntsc.rgb().size() == 320u * 240u * 3u, "NTSC raster has RGB pixels");
    check(pal.rgb().size() == static_cast<size_t>(pal.width()) * static_cast<size_t>(pal.height()) * 3u,
          "PAL OpenGL upload size matches the RGB buffer");
    check(ntsc.rgb().size() == static_cast<size_t>(ntsc.width()) * static_cast<size_t>(ntsc.height()) * 3u,
          "NTSC OpenGL upload size matches the RGB buffer");

#ifndef _WIN32
    std::signal(SIGPIPE, SIG_IGN);
#endif
    DvbtEngine restart;
    restart.setStorePath(dir / "dvbt_restart.json");
    check(restart.enter(), "DVB-T engine opens for playback teardown");
    restart.setVolume(0.5f, true);
    float pcm[480];
    restart.pullAudio(pcm, 480);
    bool silent = true;
    for (float sample : pcm) silent = silent && sample == 0.0f;
    check(silent, "DVB-T audio mute silences the callback buffer");
    for (int i = 0; i < 4; ++i) {
        const auto stopAt = std::chrono::steady_clock::now();
        restart.stopPlayback();
        const auto stopMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - stopAt).count();
        check(stopMs < 500, "DVB-T stopPlayback returns within 500 ms");
    }
    restart.leave();

    const bool haveFfmpeg = std::system("ffmpeg -hide_banner -loglevel error -version >/dev/null 2>&1") == 0;
    if (haveFfmpeg) {
        const auto tsPath = dir / "synthetic.ts";
        const std::string gen =
            "ffmpeg -y -hide_banner -loglevel error -f lavfi -i testsrc=size=320x240:rate=25 "
            "-f lavfi -i sine=frequency=440:sample_rate=48000 -t 0.6 -c:v mpeg2video -b:v 600k "
            "-c:a mp2 -f mpegts \"" +
            tsPath.string() + "\"";
        check(std::system(gen.c_str()) == 0, "ffmpeg writes a synthetic MPEG-TS");
        DvbtEngine pipe;
        pipe.setStorePath(dir / "dvbt_pipe.json");
        check(pipe.playMpegTsFile(tsPath, 1), "synthetic MPEG-TS playback starts");
        bool gotFrame = false;
        bool gotAudio = false;
        pipe.setVolume(1.0f, false);
        const auto frameDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
        std::vector<uint8_t> decoded;
        int dw = 0, dh = 0;
        size_t audioSamples = 0;
        while (std::chrono::steady_clock::now() < frameDeadline) {
            if (pipe.copyFrame(decoded, dw, dh)) {
                gotFrame = decoded.size() == static_cast<size_t>(dw) * static_cast<size_t>(dh) * 3u && dw == 640 &&
                           dh == 360 && pipe.frameSeq() > 0;
            }
            float audio[256];
            pipe.pullAudio(audio, 256);
            for (float sample : audio) {
                if (std::fabs(sample) > 0.0001f) {
                    gotAudio = true;
                    audioSamples++;
                }
            }
            if (gotFrame && gotAudio) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        check(gotFrame && pipe.frameSeq() > 0, "ffmpeg pipe playback publishes a 640x360 RGB frame");
        check(gotAudio && audioSamples > 0, "ffmpeg pipe playback decodes non-empty audio samples");
        const auto pipeStopAt = std::chrono::steady_clock::now();
        pipe.stopPlayback();
        const auto pipeStopMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - pipeStopAt)
                .count();
        check(pipeStopMs < 500, "MPEG-TS playback stopPlayback returns within 500 ms");
        check(pipe.playMpegTsFile(tsPath, 1), "synthetic MPEG-TS playback restarts");
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        const auto restartStopAt = std::chrono::steady_clock::now();
        pipe.stopPlayback();
        const auto restartStopMs =
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - restartStopAt)
                .count();
        check(restartStopMs < 500, "restarted MPEG-TS playback stops within 500 ms");
        pipe.leave();
    }
    std::filesystem::remove_all(dir);
}
