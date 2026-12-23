#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nesdr {

struct Rtl2832uDvbtStats {
    bool hasSignal = false;
    bool hasCarrier = false;
    bool hasViterbi = false;
    bool hasSync = false;
    bool hasLock = false;
    uint8_t fsmStage = 0;
    float signalDb = -120.0f;
    float snrDb = 0.0f;
    uint32_t ber = 0;
    uint32_t uncorrected = 0;
};

struct R820tPllParams {
    uint8_t mixDiv = 2;
    uint8_t divNum = 0;
    uint8_t nint = 0;
    uint8_t ni = 0;
    uint8_t si = 0;
    uint16_t sdm = 0;
    bool pwSdm = false;
};

// Pure-math & protocol helpers ported directly from Linux:
//   - drivers/media/usb/dvb-usb-v2/rtl28xxu.c
//   - drivers/media/dvb-frontends/rtl2832.c
//   - drivers/media/tuners/r820t.c (28.8 MHz crystal default)
uint32_t rtl2832CalcPsetIffreq(uint32_t ifFreqHz, uint32_t xtalHz = 28800000u);
uint32_t rtl2832CalcRsampRatio(int bandwidthHz, uint32_t xtalHz = 28800000u);
uint32_t rtl2832CalcCfreqOffRatio(int bandwidthHz, uint32_t xtalHz = 28800000u);
uint16_t rtl2832DemodCtrlValue(uint16_t addr);
uint16_t rtl2832DemodCtrlIndex(uint16_t addr, bool write);
uint32_t rtl2832UnpackDemodField(const uint8_t* bytes, uint8_t msb, uint8_t lsb);
void rtl2832PackDemodField(uint8_t* bytes, uint8_t msb, uint8_t lsb, uint32_t val);
uint8_t r820tBitRev8(uint8_t b);
uint8_t r820tXtalCapReg10(uint8_t xtalCap0p, bool isR828d);
uint32_t r820tDvbtIfFreqHz(int bandwidthHz);
R820tPllParams r820tCalcPll(uint32_t loFreqHz, uint32_t xtalHz = 28800000u, uint8_t vcoFineTune = 2);

// Resyncs an arbitrary USB bulk byte stream onto 188-byte MPEG-2 TS (0x47) packet boundaries.
class TsPacketAligner {
public:
    static constexpr size_t kPacketSize = 188;

    void reset();
    // Pushes raw bytes and appends only aligned 188-byte packets to out.
    void push(const uint8_t* data, size_t len, std::vector<uint8_t>& out);
    bool synced() const { return synced_; }

private:
    std::vector<uint8_t> buf_;
    bool synced_ = false;
};

// Returns true when an RTL2832U/RTL2838 dongle is accessible via libusb (WinUSB on Windows).
bool rtl2832uUsbDevicePresent(bool forceRefresh = false);
std::string rtl2832uUsbDeviceName();

// Truncates/starts the DVB-T diagnostic log in configDir()/dvbt_diag.log and appends lines.
void dvbtDiagReset(const std::string& header);
void dvbtDiagLog(const std::string& line);

// Unified userspace libusb-1.0 RTL2832U + R820T/R820T2 DVB-T tuner & COFDM demodulator.
// Uses the exact register sequences from Linux rtl28xxu.c, rtl2832.c, and r820t.c.
class Rtl2832uUsbDvbt {
public:
    Rtl2832uUsbDvbt();
    ~Rtl2832uUsbDvbt();

    Rtl2832uUsbDvbt(const Rtl2832uUsbDvbt&) = delete;
    Rtl2832uUsbDvbt& operator=(const Rtl2832uUsbDvbt&) = delete;

    bool openAndTune(double centerHz, int bandwidthHz, const std::function<bool()>& cancelled);
    void close();
    bool isOpen() const { return open_.load(); }

    bool readStats(Rtl2832uDvbtStats& out);
    Rtl2832uDvbtStats lastTuneStats() const;
    uint64_t tsBytesReceived() const { return tsBytesReceived_.load(); }
    uint64_t rawBytesReceived() const { return rawBytesReceived_.load(); }
    size_t readTs(uint8_t* dst, size_t maxBytes, int timeoutMs);
    std::string lastError() const;

private:
    void setError(const std::string& err);
    void pushTsBytes(const uint8_t* data, size_t len);
    void bulkReaderLoop();
#ifdef __linux__
    static void onAsyncBulk(void* transfer);
#endif

#ifdef NESDR_HAS_LIBUSB
    struct Impl;
    Impl* impl_ = nullptr;
#endif

    std::atomic<bool> open_{false};
    std::atomic<bool> readerStop_{false};
    std::atomic<bool> tuning_{false};
    std::atomic<bool> alignerReset_{false};
    std::atomic<uint64_t> tsBytesReceived_{0};
    std::atomic<uint64_t> rawBytesReceived_{0};
    std::thread readerThread_;
    double tunedHz_ = 0.0;
    int tunedBwHz_ = 0;

    mutable std::mutex opMu_;
    mutable std::mutex statsMu_;
    Rtl2832uDvbtStats lastTuneStats_{};

    mutable std::mutex errMu_;
    std::string lastError_;

    mutable std::mutex tsMu_;
    std::condition_variable tsCv_;
    std::vector<uint8_t> tsQueue_;
    size_t tsQueueHead_ = 0;
    static constexpr size_t kMaxQueueBytes = 4u * 1024u * 1024u;
};

}  // namespace nesdr
