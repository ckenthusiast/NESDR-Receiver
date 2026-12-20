#include "test_api.hpp"

#include "tv/analog_tv.hpp"
#include "tv/dvbt_engine.hpp"
#include "tv/mpeg_ts.hpp"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <thread>
#include <vector>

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

    const auto dir = std::filesystem::temp_directory_path() / "nesdr-tv-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    DvbtEngine dvbt;
    dvbt.setStorePath(dir / "dvbt_channels.json");
    check(dvbt.enter(true), "simulated DVB-T starts");
    dvbt.startScan(false);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
    while (dvbt.status().scanning && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    check(!dvbt.status().scanning, "simulated Freeview scan finishes");
    const auto services = dvbt.services();
    bool bbc = false, itv = false, film4 = false;
    for (const auto& svc : services) {
        if (svc.name == "BBC One") bbc = true;
        if (svc.name == "ITV1") itv = true;
        if (svc.name == "Film4") film4 = true;
    }
    check(bbc && itv && film4, "simulated scan finds BBC One, ITV1 and Film4");
    check(dvbt.saveChannels(), "DVB-T channel list saves");
    DvbtEngine loaded;
    loaded.setStorePath(dir / "dvbt_channels.json");
    check(loaded.loadChannels(), "DVB-T channel list loads");
    check(loaded.services().size() == services.size(), "DVB-T channel JSON round-trip keeps every service");
    check(dvbt.play("BBC One"), "simulated DVB-T playback starts");
    dvbt.tick();
    std::vector<uint8_t> frame;
    int w = 0, h = 0;
    check(dvbt.copyFrame(frame, w, h) && w == 640 && h == 360, "simulated DVB-T produces a 640x360 frame");
    dvbt.leave();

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
}
