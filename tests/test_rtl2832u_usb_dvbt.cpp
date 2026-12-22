#include "test_api.hpp"

#include "tv/rtl2832u_usb_dvbt.hpp"

#include <cstdint>
#include <vector>

void test_rtl2832u_usb_dvbt() {
    using namespace nesdr;

    // 1. RTL2832 resample ratio at 28.8 MHz crystal (exact Linux rtl2832.c formula)
    //    RSAMP_RATIO = floor(28800000 * 7 * 2^22 / bw_mode) & 0x3ffffff
    check(rtl2832CalcRsampRatio(8000000, 28800000u) == 0x00c99999u,
          "rtl2832 8 MHz rsamp_ratio matches Linux rtl2832.c");
    check(rtl2832CalcRsampRatio(7000000, 28800000u) == 0x00e66666u,
          "rtl2832 7 MHz rsamp_ratio matches Linux rtl2832.c");
    check(rtl2832CalcRsampRatio(6000000, 28800000u) == 0x010cccccu,
          "rtl2832 6 MHz rsamp_ratio matches Linux rtl2832.c");

    // 2. RTL2832 carrier frequency offset ratio at 28.8 MHz crystal
    //    CFREQ_OFF_RATIO = -floor((bw_mode << 20) / (28800000 * 7)) & 0xfffff
    const uint32_t cfreq8 = rtl2832CalcCfreqOffRatio(8000000, 28800000u);
    const uint32_t cfreq7 = rtl2832CalcCfreqOffRatio(7000000, 28800000u);
    const uint32_t cfreq6 = rtl2832CalcCfreqOffRatio(6000000, 28800000u);
    check(cfreq8 == (static_cast<uint32_t>(-static_cast<int64_t>((64000000ULL << 20) / (28800000ULL * 7ULL))) & 0xfffffu),
          "rtl2832 8 MHz cfreq_off_ratio matches Linux rtl2832.c");
    check(cfreq7 == (static_cast<uint32_t>(-static_cast<int64_t>((56000000ULL << 20) / (28800000ULL * 7ULL))) & 0xfffffu),
          "rtl2832 7 MHz cfreq_off_ratio matches Linux rtl2832.c");
    check(cfreq6 == (static_cast<uint32_t>(-static_cast<int64_t>((48000000ULL << 20) / (28800000ULL * 7ULL))) & 0xfffffu),
          "rtl2832 6 MHz cfreq_off_ratio matches Linux rtl2832.c");

    // 3. RTL2832 PSET_IFFREQ encoding for 0 Hz, 3.57 MHz (6 MHz BW), and 4.57 MHz (7/8 MHz BW)
    check(rtl2832CalcPsetIffreq(0u, 28800000u) == 0u, "rtl2832 PSET_IFFREQ for 0 Hz is 0");
    check(r820tDvbtIfFreqHz(6000000) == 3570000u, "R820T 6 MHz DVB-T IF is 3.57 MHz");
    check(r820tDvbtIfFreqHz(7000000) == 4570000u, "R820T 7 MHz DVB-T IF is 4.57 MHz");
    check(r820tDvbtIfFreqHz(8000000) == 4570000u, "R820T 8 MHz DVB-T IF is 4.57 MHz");
    const uint32_t if357 = rtl2832CalcPsetIffreq(3570000u, 28800000u);
    const uint32_t if457 = rtl2832CalcPsetIffreq(4570000u, 28800000u);
    check(if357 == 0x381112u, "rtl2832 PSET_IFFREQ for 3.57 MHz at 28.8 MHz xtal is 0x381112");
    check(if457 == 0x35d82eu, "rtl2832 PSET_IFFREQ for 4.57 MHz at 28.8 MHz xtal is 0x35d82e");

    // 4. USB CMD_DEMOD_RD / CMD_DEMOD_WR wValue & wIndex encoding (exact Linux rtl28xxu.c)
    check(rtl2832DemodCtrlValue(0x101) == 0x0120u, "CMD_DEMOD wValue for p1 reg 0x01 (I2C gate / soft rst) is 0x0120");
    check(rtl2832DemodCtrlIndex(0x101, true) == 0x0011u, "CMD_DEMOD_WR wIndex for page 1 is 0x0011");
    check(rtl2832DemodCtrlIndex(0x101, false) == 0x0001u, "CMD_DEMOD_RD wIndex for page 1 is 0x0001");
    check(rtl2832DemodCtrlValue(0x351) == 0x5120u, "CMD_DEMOD wValue for p3 reg 0x51 (FSM_STAGE) is 0x5120");
    check(rtl2832DemodCtrlIndex(0x351, false) == 0x0003u, "CMD_DEMOD_RD wIndex for page 3 is 0x0003");
    check(rtl2832DemodCtrlValue(0x019) == 0x1920u, "CMD_DEMOD wValue for p0 reg 0x19 (SDR/TS mode) is 0x1920");
    check(rtl2832DemodCtrlIndex(0x019, true) == 0x0010u, "CMD_DEMOD_WR wIndex for page 0 is 0x0010");

    // 5. RTL2832 multi-byte MSB-first bitfield packing & unpacking (preserving neighbor bits)
    {
        // DVBT_PSET_IFFREQ: {0x119, 21, 0} -> 3 bytes, bits [21:0], upper 2 bits [23:22] preserved
        uint8_t buf[3] = {0xc0, 0x00, 0x00};
        rtl2832PackDemodField(buf, 21, 0, if457);
        check(buf[0] == 0xf5 && buf[1] == 0xd8 && buf[2] == 0x2e,
              "PSET_IFFREQ 3-byte big-endian pack preserves upper bits [23:22]");
        check(rtl2832UnpackDemodField(buf, 21, 0) == if457,
              "PSET_IFFREQ unpack round-trips 0x35d82e");
    }
    {
        // DVBT_RSAMP_RATIO: {0x19f, 27, 2} -> 4 bytes, bits [27:2], preserving [31:28] and [1:0]
        uint8_t buf[4] = {0xa0, 0x00, 0x00, 0x03};
        const uint32_t rs8 = rtl2832CalcRsampRatio(8000000, 28800000u);  // 0x00c99999
        rtl2832PackDemodField(buf, 27, 2, rs8);
        check((buf[0] & 0xf0) == 0xa0 && (buf[3] & 0x03) == 0x03,
              "RSAMP_RATIO 4-byte pack preserves bits [31:28] and [1:0]");
        check(rtl2832UnpackDemodField(buf, 27, 2) == rs8,
              "RSAMP_RATIO 4-byte unpack round-trips 0x00c99999");
    }
    {
        // DVBT_FSM_STAGE: {0x351, 6, 3} -> 1 byte, bits [6:3]
        uint8_t fsmByte = static_cast<uint8_t>((11u << 3) | 0x85u);
        check(rtl2832UnpackDemodField(&fsmByte, 6, 3) == 11u,
              "FSM_STAGE unpack extracts 11 from p3 reg 0x51 bits [6:3]");
    }

    // 6. R820T bit-reversal (reg 0x00 ID 0x69 <-> 0x96) and XTAL_HIGH_CAP_0P drive selection
    check(r820tBitRev8(0x69) == 0x96 && r820tBitRev8(0x96) == 0x69,
          "r820tBitRev8 reverses R820T/R820T2 chip ID 0x69 <-> 0x96");
    check(r820tBitRev8(0x02) == 0x40, "r820tBitRev8 maps raw bit 1 -> PLL lock bit 6 (0x40)");
    bool bitrevInvolution = true;
    for (int v = 0; v < 256; ++v) {
        if (r820tBitRev8(r820tBitRev8(static_cast<uint8_t>(v))) != static_cast<uint8_t>(v)) {
            bitrevInvolution = false;
            break;
        }
    }
    check(bitrevInvolution, "r820tBitRev8 is an exact involution for all 256 byte values");
    check(r820tXtalCapReg10(0x00, false) == 0x00,
          "R820T/R820T2 uses XTAL_HIGH_CAP_0P (bit 3 = 0, matching Linux r820t.c)");
    check(r820tXtalCapReg10(0x00, true) == 0x08,
          "R828D uses XTAL_LOW_CAP_0P (bit 3 = 1)");

    // 7. R820T PLL/divider math (UK Freeview UHF Ch 22 = 482 MHz, Ch 40 = 626 MHz, VHF = 205.5 MHz)
    {
        const auto pll = r820tCalcPll(482000000u + 4570000u, 28800000u, 2);
        check(pll.mixDiv == 4, "R820T PLL mixDiv=4 for UHF 486.57 MHz LO");
        check(pll.divNum == 1, "R820T PLL divNum=1 for UHF 486.57 MHz LO");
        check(pll.nint == 33, "R820T PLL nint=33 for UHF 486.57 MHz LO");
        check(pll.ni == 5 && pll.si == 0, "R820T PLL ni/si decomposition for nint=33");
        check(!pll.pwSdm && pll.sdm > 0, "R820T PLL fractional SDM active for 486.57 MHz LO");
    }
    {
        const auto pll = r820tCalcPll(626000000u + 4570000u, 28800000u, 2);
        check(pll.mixDiv == 4 && pll.divNum == 1, "R820T PLL mixDiv=4 divNum=1 for UHF 630.57 MHz LO");
        check(pll.nint == 43, "R820T PLL nint=43 for UHF 630.57 MHz LO");
        check(pll.ni == 7 && pll.si == 2, "R820T PLL ni/si decomposition for nint=43");
    }
    {
        const auto pll = r820tCalcPll(205500000u + 4570000u, 28800000u, 2);
        check(pll.mixDiv == 16 && pll.divNum == 3, "R820T PLL mixDiv=16 divNum=3 for VHF 210.07 MHz LO");
    }

    // 8. 188-byte MPEG-2 TS 0x47 sync-byte packet aligner, resync, and reset() across retunes
    {
        TsPacketAligner aligner;
        std::vector<uint8_t> stream;
        // Leading garbage containing a decoy 0x47 byte
        stream.push_back(0xaa);
        stream.push_back(0x47);
        stream.push_back(0xbb);
        stream.push_back(0xcc);
        // 3 valid 188-byte TS packets
        for (int p = 0; p < 3; ++p) {
            stream.push_back(0x47);
            stream.push_back(static_cast<uint8_t>(0x10 + p));
            for (int k = 2; k < 188; ++k) stream.push_back(static_cast<uint8_t>((p * 37 + k) & 0xff));
        }
        // Inject 5 garbage bytes, then 2 more valid TS packets to test resync
        for (int g = 0; g < 5; ++g) stream.push_back(static_cast<uint8_t>(0xfe - g));
        for (int p = 3; p < 5; ++p) {
            stream.push_back(0x47);
            stream.push_back(static_cast<uint8_t>(0x10 + p));
            for (int k = 2; k < 188; ++k) stream.push_back(static_cast<uint8_t>((p * 37 + k) & 0xff));
        }

        std::vector<uint8_t> out;
        // Feed in irregular chunks (53 bytes at a time)
        for (size_t off = 0; off < stream.size(); off += 53) {
            const size_t n = std::min<size_t>(53, stream.size() - off);
            aligner.push(stream.data() + off, n, out);
        }
        check(aligner.synced(), "TS packet aligner locked onto 188-byte sync");
        check(out.size() == 5u * 188u, "TS packet aligner recovered all 5 packets across garbage and resync");
        bool allSync = (out.size() == 5u * 188u);
        for (size_t i = 0; i < 5 && allSync; ++i) {
            if (out[i * 188u] != 0x47 || out[i * 188u + 1u] != static_cast<uint8_t>(0x10 + i)) {
                allSync = false;
            }
        }
        check(allSync, "Every aligned TS packet starts with 0x47 and preserves payload order");

        // Verify reset() drops partial buffer and re-locks cleanly on a new channel
        aligner.reset();
        check(!aligner.synced(), "TS packet aligner reset() clears sync state for channel retune");
        std::vector<uint8_t> afterReset;
        std::vector<uint8_t> ch2(2 * 188 + 7, 0x00);
        ch2[7] = 0x47;
        ch2[8] = 0x55;
        ch2[7 + 188] = 0x47;
        ch2[8 + 188] = 0x56;
        aligner.push(ch2.data(), ch2.size(), afterReset);
        check(aligner.synced() && afterReset.size() == 2u * 188u && afterReset[1] == 0x55 && afterReset[189] == 0x56,
              "TS packet aligner cleanly re-locks on new channel after reset()");
    }
}
