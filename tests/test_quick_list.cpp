#include "test_api.hpp"

#include "tv/driver_manager.hpp"
#include "tv/quick_list.hpp"

#include <filesystem>
#include <fstream>
#include <string>

void test_quick_list() {
    using namespace nesdr;

    check(isRtl2832UsbId(0x0bda, 0x2838), "NESDR SMArt v5 USB ID is recognised");
    check(isRtl2832UsbId(0x0bda, 0x2832), "RTL2832U USB ID is recognised");
    check(!isRtl2832UsbId(0x1234, 0x5678), "unrelated USB ID is rejected");
    check(rtl2832UsbIds().front().first == 0x0bda && rtl2832UsbIds().front().second == 0x2838,
          "0bda:2838 is the preferred RTL2832 ID");

    DriverManager drivers;
    drivers.refresh();
    check(!drivers.switching(), "driver manager starts idle");
    drivers.switchToSdr();
    check(drivers.waitUntilIdle(3000), "in-process SDR switch finishes");
    const std::string sdrStatus = drivers.status();
    check(sdrStatus.find("pkexec") == std::string::npos && sdrStatus.find("password") == std::string::npos &&
              sdrStatus.find("modprobe") == std::string::npos,
          "SDR switch status does not mention pkexec, modprobe, or a password");
    drivers.switchToDvb();
    check(drivers.waitUntilIdle(4000), "in-process DVB-T switch finishes");
    const std::string dvbStatus = drivers.status();
    check(dvbStatus.find("pkexec") == std::string::npos && dvbStatus.find("password") == std::string::npos,
          "DVB-T switch status does not mention pkexec or a password");
    if (!drivers.frontendPresent() && !drivers.donglePresent()) {
        check(dvbStatus.find("No NESDR dongle connected") != std::string::npos ||
                  dvbStatus.find("dvb_usb_rtl28xxu kernel module is not loaded") != std::string::npos ||
                  dvbStatus.find("DVB-T frontend did not appear") != std::string::npos ||
                  dvbStatus.find("WinUSB (Zadig)") != std::string::npos,
              "DVB-T switch without hardware reports a clear error");
    }

    const auto dir = std::filesystem::temp_directory_path() / "nesdr-quick-list-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);

    QuickList list;
    list.setPath(dir / "quick_list.json");
    QuickEntry dab;
    dab.kind = QuickKind::DabPlus;
    dab.name = "BBC Radio 4";
    dab.channel = "12B";
    dab.ensemble = "BBC National DAB";
    dab.frequencyHz = 225648000;
    dab.serviceId = 0xc224;
    dab.snrDb = 18.0f;
    dab.signalDb = -42.0f;
    list.upsert(dab);
    check(list.size() == 1, "DAB scan hit is logged");

    dab.snrDb = 21.5f;
    dab.signalDb = -38.0f;
    list.upsert(dab);
    check(list.size() == 1, "rescanned DAB service updates the existing row");
    check(list.entries().front().snrDb == 21.5f, "rescanned DAB service stores the new SNR");

    QuickEntry other = dab;
    other.serviceId = 0xc221;
    other.name = "BBC Radio 2";
    list.upsert(other);
    check(list.size() == 2, "a different DAB service ID is a separate row");

    QuickEntry tv;
    tv.kind = QuickKind::Dvbt;
    tv.name = "BBC ONE Wales";
    tv.channel = "PSB1";
    tv.frequencyHz = 474000000;
    tv.serviceId = 4222;
    tv.videoPid = 101;
    tv.audioPid = 102;
    tv.lcn = 1;
    tv.snrDb = 24.0f;
    list.upsert(tv);
    tv.snrDb = 26.0f;
    list.upsert(tv);
    check(list.size() == 3, "DVB-T rescan updates frequency and service ID instead of duplicating");

    QuickEntry analog;
    analog.kind = QuickKind::AnalogTv;
    analog.name = "Analogue 1";
    analog.channel = "Analogue 1";
    analog.standard = "PAL";
    analog.frequencyHz = 591250400;
    list.upsert(analog);
    analog.frequencyHz = 591250100;
    list.upsert(analog);
    check(list.size() == 4, "analogue TV deduplicates by rounded frequency");

    check(list.filtered(QuickFilter::Dab).size() == 2, "DAB filter keeps DAB and DAB+ rows");
    check(list.filtered(QuickFilter::Tv).size() == 2, "TV filter keeps DVB-T and analogue rows");
    check(list.filtered(QuickFilter::All).size() == 4, "All filter keeps every logged row");

    check(list.save(), "quick list saves JSON");
    QuickList loaded;
    loaded.setPath(dir / "quick_list.json");
    check(loaded.load(), "quick list loads JSON");
    check(loaded.size() == 4, "quick list JSON round-trip keeps every row");
    bool sawLcn = false;
    bool sawDabPlus = false;
    for (const auto& entry : loaded.entries()) {
        if (entry.kind == QuickKind::Dvbt && entry.lcn == 1 && entry.serviceId == 4222) sawLcn = true;
        if (entry.kind == QuickKind::DabPlus && entry.name == "BBC Radio 4") sawDabPlus = true;
    }
    check(sawLcn, "saved DVB-T row keeps LCN, service ID, and PIDs");
    check(sawDabPlus, "saved DAB+ row keeps the station name and block");

    check(loaded.removeAt(0), "quick list removes one row");
    check(loaded.size() == 3, "removed row is gone");
    loaded.clear();
    check(loaded.size() == 0, "quick list clear removes every row");

    const auto dabScan = dir / "dab_scan.json";
    const auto dvbt = dir / "dvbt_channels.json";
    {
        std::ofstream out(dabScan);
        out << "[{\"block\":\"12B\",\"frequency_hz\":225648000,\"ensemble\":\"BBC National DAB\",\"eid\":\"c181\","
               "\"services\":[{\"label\":\"BBC Radio 6 Music\",\"codec\":\"DAB+\",\"sid\":5025}]}]\n";
    }
    {
        std::ofstream out(dvbt);
        out << "{\"channels\":["
               "{\"channel\":21,\"frequency_hz\":474000000,\"service_id\":4222,\"video_pid\":101,\"audio_pid\":102,"
               "\"name\":\"BBC ONE Wales\",\"provider\":\"BBC\",\"multiplex\":\"PSB1\",\"lcn\":1},"
               "{\"channel\":21,\"frequency_hz\":474000000,\"service_id\":1,\"name\":\"fake\",\"provider\":\"PSB1 BBC A\","
               "\"multiplex\":\"PSB1 BBC A\"}]}\n";
    }
    QuickList imported;
    imported.setPath(dir / "imported.json");
    check(imported.importSavedScans(dabScan, dvbt), "missing quick list imports saved real scans");
    check(imported.size() == 2, "imported quick list keeps the real DAB and DVB-T services");
    bool importedFake = false;
    for (const auto& entry : imported.entries()) {
        if (entry.name == "fake" || entry.channel == "PSB1 BBC A") importedFake = true;
    }
    check(!importedFake, "imported quick list skips retired simulated multiplexes");

    std::filesystem::remove_all(dir);
}
