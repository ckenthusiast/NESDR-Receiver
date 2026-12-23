// Unified userspace libusb-1.0 RTL2832U + R820T/R820T2 DVB-T driver.
// Register maps, init tables, COFDM demodulator math, and R820T DVB-T tuning
// sequences are ported directly from the upstream Linux kernel (GPLv2):
//   - drivers/media/usb/dvb-usb-v2/rtl28xxu.h & rtl28xxu.c
//   - drivers/media/dvb-frontends/rtl2832_priv.h & rtl2832.c
//   - drivers/media/tuners/r820t.c

#include "tv/rtl2832u_usb_dvbt.hpp"

#include "tv/driver_manager.hpp"
#include "util/paths.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fstream>

#ifdef NESDR_HAS_LIBUSB
#include <libusb-1.0/libusb.h>
#endif

namespace nesdr {

namespace {

constexpr uint32_t kDefaultXtalHz = 28800000u;

// USB command index values from rtl28xxu.h
constexpr uint16_t kCmdDemodRd = 0x0000;
constexpr uint16_t kCmdDemodWr = 0x0010;
constexpr uint16_t kCmdUsbRd   = 0x0100;
constexpr uint16_t kCmdUsbWr   = 0x0110;
constexpr uint16_t kCmdSysRd   = 0x0200;
constexpr uint16_t kCmdSysWr   = 0x0210;
constexpr uint16_t kCmdI2cRd   = 0x0300;
constexpr uint16_t kCmdI2cWr   = 0x0310;

// USB & SYS registers from rtl28xxu.h
constexpr uint16_t kUsbSysctl0     = 0x2000;
constexpr uint16_t kUsbEpaCfg      = 0x2144;
constexpr uint16_t kUsbEpaCtl      = 0x2148;
constexpr uint16_t kUsbEpaMaxpkt   = 0x2158;
constexpr uint16_t kUsbEpaFifoCfg  = 0x2160;
constexpr uint16_t kSysDemodCtl    = 0x3000;
constexpr uint16_t kSysGpioOutVal  = 0x3001;
constexpr uint16_t kSysGpioOutEn   = 0x3003;
constexpr uint16_t kSysGpioDir     = 0x3004;
constexpr uint16_t kSysDemodCtl1   = 0x300B;

// Demod bit-field definitions from rtl2832_priv.h & rtl2832.c
enum DvbtRegBit {
    DVBT_SOFT_RST,
    DVBT_IIC_REPEAT,
    DVBT_RSD_BER_FAIL_VAL,
    DVBT_EN_BK_TRK,
    DVBT_AD_EN_REG,
    DVBT_AD_EN_REG1,
    DVBT_EN_BBIN,
    DVBT_MGD_THD0,
    DVBT_MGD_THD1,
    DVBT_MGD_THD2,
    DVBT_MGD_THD3,
    DVBT_MGD_THD4,
    DVBT_MGD_THD5,
    DVBT_MGD_THD6,
    DVBT_MGD_THD7,
    DVBT_EN_CACQ_NOTCH,
    DVBT_AD_AV_REF,
    DVBT_REG_PI,
    DVBT_PIP_ON,
    DVBT_SCALE1_B92,
    DVBT_SCALE1_B93,
    DVBT_SCALE1_BA7,
    DVBT_SCALE1_BA9,
    DVBT_SCALE1_BAA,
    DVBT_SCALE1_BAB,
    DVBT_SCALE1_BAC,
    DVBT_SCALE1_BB0,
    DVBT_SCALE1_BB1,
    DVBT_KB_P1,
    DVBT_KB_P2,
    DVBT_KB_P3,
    DVBT_K1_CR_STEP12,
    DVBT_TRK_KS_P2,
    DVBT_TRK_KS_I2,
    DVBT_TR_THD_SET2,
    DVBT_TRK_KC_I2,
    DVBT_CR_THD_SET2,
    DVBT_PSET_IFFREQ,
    DVBT_SPEC_INV,
    DVBT_RSAMP_RATIO,
    DVBT_CFREQ_OFF_RATIO,
    DVBT_FSM_STAGE,
    DVBT_POLAR_RF_AGC,
    DVBT_POLAR_IF_AGC,
    DVBT_AAGC_HOLD,
    DVBT_EN_RF_AGC,
    DVBT_EN_IF_AGC,
    DVBT_IF_AGC_MAN,
    DVBT_RF_AGC_MAN,
    DVBT_IF_AGC_MIN,
    DVBT_IF_AGC_MAX,
    DVBT_RF_AGC_MIN,
    DVBT_RF_AGC_MAX,
    DVBT_DAGC_TRG_VAL,
    DVBT_AGC_TARG_VAL_0,
    DVBT_AGC_TARG_VAL_8_1,
    DVBT_AAGC_LOOP_GAIN,
    DVBT_LOOP_GAIN2_3_0,
    DVBT_LOOP_GAIN2_4,
    DVBT_LOOP_GAIN3,
    DVBT_VTOP1,
    DVBT_VTOP2,
    DVBT_VTOP3,
    DVBT_KRF1,
    DVBT_KRF2,
    DVBT_KRF3,
    DVBT_KRF4,
    DVBT_SERIAL,
    DVBT_CDIV_PH0,
    DVBT_CDIV_PH1,
    DVBT_MPEG_IO_OPT_2_2,
    DVBT_MPEG_IO_OPT_1_0,
    DVBT_AD7_SETTING,
    DVBT_REG_GPE,
    DVBT_REG_COUNT
};

struct RegEntry {
    uint16_t startAddr;
    uint8_t msb;
    uint8_t lsb;
};

struct RegVal {
    DvbtRegBit reg;
    uint32_t value;
};

// Exact bit-field addresses from Linux drivers/media/dvb-frontends/rtl2832.c
constexpr RegEntry kDemodRegs[DVBT_REG_COUNT] = {
    /* DVBT_SOFT_RST         */ {0x101,  2, 2},
    /* DVBT_IIC_REPEAT       */ {0x101,  3, 3},
    /* DVBT_RSD_BER_FAIL_VAL */ {0x18f, 15, 0},
    /* DVBT_EN_BK_TRK        */ {0x1a6,  7, 7},
    /* DVBT_AD_EN_REG        */ {0x008,  7, 7},
    /* DVBT_AD_EN_REG1       */ {0x008,  6, 6},
    /* DVBT_EN_BBIN          */ {0x1b1,  0, 0},
    /* DVBT_MGD_THD0         */ {0x195,  7, 0},
    /* DVBT_MGD_THD1         */ {0x196,  7, 0},
    /* DVBT_MGD_THD2         */ {0x197,  7, 0},
    /* DVBT_MGD_THD3         */ {0x198,  7, 0},
    /* DVBT_MGD_THD4         */ {0x199,  7, 0},
    /* DVBT_MGD_THD5         */ {0x19a,  7, 0},
    /* DVBT_MGD_THD6         */ {0x19b,  7, 0},
    /* DVBT_MGD_THD7         */ {0x19c,  7, 0},
    /* DVBT_EN_CACQ_NOTCH    */ {0x161,  4, 4},
    /* DVBT_AD_AV_REF        */ {0x009,  6, 0},
    /* DVBT_REG_PI           */ {0x00a,  2, 0},
    /* DVBT_PIP_ON           */ {0x021,  3, 3},
    /* DVBT_SCALE1_B92       */ {0x292,  7, 0},
    /* DVBT_SCALE1_B93       */ {0x293,  7, 0},
    /* DVBT_SCALE1_BA7       */ {0x2a7,  7, 0},
    /* DVBT_SCALE1_BA9       */ {0x2a9,  7, 0},
    /* DVBT_SCALE1_BAA       */ {0x2aa,  7, 0},
    /* DVBT_SCALE1_BAB       */ {0x2ab,  7, 0},
    /* DVBT_SCALE1_BAC       */ {0x2ac,  7, 0},
    /* DVBT_SCALE1_BB0       */ {0x2b0,  7, 0},
    /* DVBT_SCALE1_BB1       */ {0x2b1,  7, 0},
    /* DVBT_KB_P1            */ {0x164,  3, 1},
    /* DVBT_KB_P2            */ {0x164,  6, 4},
    /* DVBT_KB_P3            */ {0x165,  2, 0},
    /* DVBT_K1_CR_STEP12     */ {0x2ad,  9, 4},
    /* DVBT_TRK_KS_P2        */ {0x16f,  2, 0},
    /* DVBT_TRK_KS_I2        */ {0x170,  5, 3},
    /* DVBT_TR_THD_SET2      */ {0x172,  3, 0},
    /* DVBT_TRK_KC_I2        */ {0x175,  2, 0},
    /* DVBT_CR_THD_SET2      */ {0x176,  7, 6},
    /* DVBT_PSET_IFFREQ      */ {0x119, 21, 0},
    /* DVBT_SPEC_INV         */ {0x115,  0, 0},
    /* DVBT_RSAMP_RATIO      */ {0x19f, 27, 2},
    /* DVBT_CFREQ_OFF_RATIO  */ {0x19d, 23, 4},
    /* DVBT_FSM_STAGE        */ {0x351,  6, 3},
    /* DVBT_POLAR_RF_AGC     */ {0x00e,  1, 1},
    /* DVBT_POLAR_IF_AGC     */ {0x00e,  0, 0},
    /* DVBT_AAGC_HOLD        */ {0x104,  5, 5},
    /* DVBT_EN_RF_AGC        */ {0x104,  6, 6},
    /* DVBT_EN_IF_AGC        */ {0x104,  7, 7},
    /* DVBT_IF_AGC_MAN       */ {0x10c,  6, 6},
    /* DVBT_RF_AGC_MAN       */ {0x10e,  6, 6},
    /* DVBT_IF_AGC_MIN       */ {0x108,  7, 0},
    /* DVBT_IF_AGC_MAX       */ {0x109,  7, 0},
    /* DVBT_RF_AGC_MIN       */ {0x10a,  7, 0},
    /* DVBT_RF_AGC_MAX       */ {0x10b,  7, 0},
    /* DVBT_DAGC_TRG_VAL     */ {0x112,  7, 0},
    /* DVBT_AGC_TARG_VAL_0   */ {0x102,  0, 0},
    /* DVBT_AGC_TARG_VAL_8_1 */ {0x103,  7, 0},
    /* DVBT_AAGC_LOOP_GAIN   */ {0x1c7,  5, 1},
    /* DVBT_LOOP_GAIN2_3_0   */ {0x104,  4, 1},
    /* DVBT_LOOP_GAIN2_4     */ {0x105,  7, 7},
    /* DVBT_LOOP_GAIN3       */ {0x1c8,  4, 0},
    /* DVBT_VTOP1            */ {0x106,  5, 0},
    /* DVBT_VTOP2            */ {0x1c9,  5, 0},
    /* DVBT_VTOP3            */ {0x1ca,  5, 0},
    /* DVBT_KRF1             */ {0x1cb,  7, 0},
    /* DVBT_KRF2             */ {0x107,  7, 0},
    /* DVBT_KRF3             */ {0x1cd,  7, 0},
    /* DVBT_KRF4             */ {0x1ce,  7, 0},
    /* DVBT_SERIAL           */ {0x17c,  4, 4},
    /* DVBT_CDIV_PH0         */ {0x17d,  3, 0},
    /* DVBT_CDIV_PH1         */ {0x17d,  7, 4},
    /* DVBT_MPEG_IO_OPT_2_2  */ {0x006,  7, 7},
    /* DVBT_MPEG_IO_OPT_1_0  */ {0x007,  7, 6},
    /* DVBT_AD7_SETTING      */ {0x011, 15, 0},
    /* DVBT_REG_GPE          */ {0x00d,  7, 7},
};

// Exact rtl2832_initial_regs from Linux rtl2832.c
constexpr RegVal kRtl2832InitialRegs[] = {
    {DVBT_AD_EN_REG,        0x1},
    {DVBT_AD_EN_REG1,       0x1},
    {DVBT_RSD_BER_FAIL_VAL, 0x2800},
    {DVBT_MGD_THD0,         0x10},
    {DVBT_MGD_THD1,         0x20},
    {DVBT_MGD_THD2,         0x20},
    {DVBT_MGD_THD3,         0x40},
    {DVBT_MGD_THD4,         0x22},
    {DVBT_MGD_THD5,         0x32},
    {DVBT_MGD_THD6,         0x37},
    {DVBT_MGD_THD7,         0x39},
    {DVBT_EN_BK_TRK,        0x0},
    {DVBT_EN_CACQ_NOTCH,    0x0},
    {DVBT_AD_AV_REF,        0x2a},
    {DVBT_REG_PI,           0x6},
    {DVBT_PIP_ON,           0x0},
    {DVBT_CDIV_PH0,         0x8},
    {DVBT_CDIV_PH1,         0x8},
    {DVBT_SCALE1_B92,       0x4},
    {DVBT_SCALE1_B93,       0xb0},
    {DVBT_SCALE1_BA7,       0x78},
    {DVBT_SCALE1_BA9,       0x28},
    {DVBT_SCALE1_BAA,       0x59},
    {DVBT_SCALE1_BAB,       0x83},
    {DVBT_SCALE1_BAC,       0xd4},
    {DVBT_SCALE1_BB0,       0x65},
    {DVBT_SCALE1_BB1,       0x43},
    {DVBT_KB_P1,            0x1},
    {DVBT_KB_P2,            0x4},
    {DVBT_KB_P3,            0x7},
    {DVBT_K1_CR_STEP12,     0xa},
    {DVBT_REG_GPE,          0x1},
    {DVBT_SERIAL,           0x0},
    {DVBT_CDIV_PH0,         0x9},
    {DVBT_CDIV_PH1,         0x9},
    {DVBT_MPEG_IO_OPT_2_2,  0x0},
    {DVBT_MPEG_IO_OPT_1_0,  0x0},
    {DVBT_TRK_KS_P2,        0x4},
    {DVBT_TRK_KS_I2,        0x7},
    {DVBT_TR_THD_SET2,      0x6},
    {DVBT_TRK_KC_I2,        0x5},
    {DVBT_CR_THD_SET2,      0x1},
};

// Exact rtl2832_tuner_init_r820t from Linux rtl2832_priv.h
constexpr RegVal kRtl2832TunerInitR820t[] = {
    {DVBT_DAGC_TRG_VAL,     0x39},
    {DVBT_AGC_TARG_VAL_0,   0x0},
    {DVBT_AGC_TARG_VAL_8_1, 0x40},
    {DVBT_AAGC_LOOP_GAIN,   0x16},
    {DVBT_LOOP_GAIN2_3_0,   0x8},
    {DVBT_LOOP_GAIN2_4,     0x1},
    {DVBT_LOOP_GAIN3,       0x18},
    {DVBT_VTOP1,            0x35},
    {DVBT_VTOP2,            0x21},
    {DVBT_VTOP3,            0x21},
    {DVBT_KRF1,             0x0},
    {DVBT_KRF2,             0x40},
    {DVBT_KRF3,             0x10},
    {DVBT_KRF4,             0x10},
    {DVBT_IF_AGC_MIN,       0x80},
    {DVBT_IF_AGC_MAX,       0x7f},
    {DVBT_RF_AGC_MIN,       0x80},
    {DVBT_RF_AGC_MAX,       0x7f},
    {DVBT_POLAR_RF_AGC,     0x0},
    {DVBT_POLAR_IF_AGC,     0x0},
    {DVBT_AD7_SETTING,      0xe9f4},
    {DVBT_SPEC_INV,         0x1},
};

// Exact bw_params[3][32] from Linux rtl2832.c (6, 7, 8 MHz)
constexpr uint8_t kRtl2832BwParams[3][32] = {
    // 6 MHz
    {
        0xf5, 0xff, 0x15, 0x38, 0x5d, 0x6d, 0x52, 0x07, 0xfa, 0x2f,
        0x53, 0xf5, 0x3f, 0xca, 0x0b, 0x91, 0xea, 0x30, 0x63, 0xb2,
        0x13, 0xda, 0x0b, 0xc4, 0x18, 0x7e, 0x16, 0x66, 0x08, 0x67,
        0x19, 0xe0,
    },
    // 7 MHz
    {
        0xe7, 0xcc, 0xb5, 0xba, 0xe8, 0x2f, 0x67, 0x61, 0x00, 0xaf,
        0x86, 0xf2, 0xbf, 0x59, 0x04, 0x11, 0xb6, 0x33, 0xa4, 0x30,
        0x15, 0x10, 0x0a, 0x42, 0x18, 0xf8, 0x17, 0xd9, 0x07, 0x22,
        0x19, 0x10,
    },
    // 8 MHz
    {
        0x09, 0xf6, 0xd2, 0xa7, 0x9a, 0xc9, 0x27, 0x77, 0x06, 0xbf,
        0xec, 0xf4, 0x4f, 0x0b, 0xfc, 0x01, 0x63, 0x35, 0x54, 0xa7,
        0x16, 0x66, 0x08, 0xb4, 0x19, 0x6e, 0x19, 0x65, 0x05, 0xc8,
        0x19, 0xe0,
    },
};

// Exact R820T constants from Linux drivers/media/tuners/r820t.c
constexpr uint8_t kR820tShadowStart = 5;
constexpr size_t kR820tNumRegs = 27;
constexpr uint8_t kR820tVerNum = 49;
constexpr uint8_t kR820tVcoPowerRef = 0x02;

constexpr uint8_t kR820tInitArray[kR820tNumRegs] = {
    0x83, 0x32, 0x75,             // 05 to 07
    0xc0, 0x40, 0xd6, 0x6c,       // 08 to 0b
    0xf5, 0x63, 0x75, 0x68,       // 0c to 0f
    0x6c, 0x83, 0x80, 0x00,       // 10 to 13
    0x0f, 0x00, 0xc0, 0x30,       // 14 to 17
    0x48, 0xcc, 0x60, 0x00,       // 18 to 1b
    0x54, 0xae, 0x4a, 0xc0        // 1c to 1f
};

struct R820tFreqRange {
    uint32_t freqMhz;
    uint8_t openD;
    uint8_t rfMuxPloy;
    uint8_t tfC;
    uint8_t xtalCap20p;
    uint8_t xtalCap10p;
    uint8_t xtalCap0p;
};

constexpr R820tFreqRange kR820tFreqRanges[] = {
    {  0, 0x08, 0x02, 0xdf, 0x02, 0x01, 0x00},
    { 50, 0x08, 0x02, 0xbe, 0x02, 0x01, 0x00},
    { 55, 0x08, 0x02, 0x8b, 0x02, 0x01, 0x00},
    { 60, 0x08, 0x02, 0x7b, 0x02, 0x01, 0x00},
    { 65, 0x08, 0x02, 0x69, 0x02, 0x01, 0x00},
    { 70, 0x08, 0x02, 0x58, 0x02, 0x01, 0x00},
    { 75, 0x00, 0x02, 0x44, 0x02, 0x01, 0x00},
    { 80, 0x00, 0x02, 0x44, 0x02, 0x01, 0x00},
    { 90, 0x00, 0x02, 0x34, 0x01, 0x01, 0x00},
    {100, 0x00, 0x02, 0x34, 0x01, 0x01, 0x00},
    {110, 0x00, 0x02, 0x24, 0x01, 0x01, 0x00},
    {120, 0x00, 0x02, 0x24, 0x01, 0x01, 0x00},
    {140, 0x00, 0x02, 0x14, 0x01, 0x01, 0x00},
    {180, 0x00, 0x02, 0x13, 0x00, 0x00, 0x00},
    {220, 0x00, 0x02, 0x13, 0x00, 0x00, 0x00},
    {250, 0x00, 0x02, 0x11, 0x00, 0x00, 0x00},
    {280, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00},
    {310, 0x00, 0x41, 0x00, 0x00, 0x00, 0x00},
    {450, 0x00, 0x41, 0x00, 0x00, 0x00, 0x00},
    {588, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00},
    {650, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00},
};

std::mutex& diagLogMu() {
    static std::mutex mu;
    return mu;
}

std::string diagTimestamp() {
    const std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &now);
#else
    localtime_r(&now, &tmBuf);
#endif
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec);
    return buf;
}

uint64_t bwModeConst(int bandwidthHz) {
    if (bandwidthHz <= 6500000) return 48000000ULL;
    if (bandwidthHz <= 7500000) return 56000000ULL;
    return 64000000ULL;
}

int bwTableIndex(int bandwidthHz) {
    if (bandwidthHz <= 6500000) return 0;
    if (bandwidthHz <= 7500000) return 1;
    return 2;
}

}  // namespace

// ---------------------------------------------------------------------------
// Pure-math helpers (unit-tested)
// ---------------------------------------------------------------------------

uint32_t rtl2832CalcPsetIffreq(uint32_t ifFreqHz, uint32_t xtalHz) {
    if (xtalHz == 0) return 0;
    uint64_t v = static_cast<uint64_t>(ifFreqHz % xtalHz);
    v *= 0x400000ULL;
    v /= xtalHz;
    v = static_cast<uint64_t>(-static_cast<int64_t>(v));
    return static_cast<uint32_t>(v & 0x3fffffULL);
}

uint32_t rtl2832CalcRsampRatio(int bandwidthHz, uint32_t xtalHz) {
    const uint64_t bwMode = bwModeConst(bandwidthHz);
    uint64_t num = static_cast<uint64_t>(xtalHz) * 7ULL;
    num *= 0x400000ULL;
    num /= bwMode;
    return static_cast<uint32_t>(num & 0x3ffffffULL);
}

uint32_t rtl2832CalcCfreqOffRatio(int bandwidthHz, uint32_t xtalHz) {
    if (xtalHz == 0) return 0;
    const uint64_t bwMode = bwModeConst(bandwidthHz);
    uint64_t num = bwMode << 20;
    const uint64_t den = static_cast<uint64_t>(xtalHz) * 7ULL;
    num /= den;
    num = static_cast<uint64_t>(-static_cast<int64_t>(num));
    return static_cast<uint32_t>(num & 0xfffffULL);
}

uint16_t rtl2832DemodCtrlValue(uint16_t addr) {
    const uint8_t reg = static_cast<uint8_t>(addr & 0xffu);
    return static_cast<uint16_t>((static_cast<uint16_t>(reg) << 8) | 0x20u);
}

uint16_t rtl2832DemodCtrlIndex(uint16_t addr, bool write) {
    const uint8_t page = static_cast<uint8_t>((addr >> 8) & 0xffu);
    return static_cast<uint16_t>((write ? kCmdDemodWr : kCmdDemodRd) | page);
}

uint32_t rtl2832UnpackDemodField(const uint8_t* bytes, uint8_t msb, uint8_t lsb) {
    const uint8_t len = static_cast<uint8_t>((msb >> 3) + 1);
    const uint32_t mask = static_cast<uint32_t>((1ULL << (msb - lsb + 1)) - 1ULL);
    uint32_t tmp = 0;
    for (uint8_t i = 0; i < len; ++i) {
        tmp |= static_cast<uint32_t>(bytes[i]) << ((len - 1 - i) * 8);
    }
    return (tmp >> lsb) & mask;
}

void rtl2832PackDemodField(uint8_t* bytes, uint8_t msb, uint8_t lsb, uint32_t val) {
    const uint8_t len = static_cast<uint8_t>((msb >> 3) + 1);
    const uint32_t mask = static_cast<uint32_t>((1ULL << (msb - lsb + 1)) - 1ULL);
    uint32_t tmp = 0;
    for (uint8_t i = 0; i < len; ++i) {
        tmp |= static_cast<uint32_t>(bytes[i]) << ((len - 1 - i) * 8);
    }
    tmp = (tmp & ~(mask << lsb)) | ((val & mask) << lsb);
    for (uint8_t i = 0; i < len; ++i) {
        bytes[i] = static_cast<uint8_t>((tmp >> ((len - 1 - i) * 8)) & 0xffu);
    }
}

uint8_t r820tBitRev8(uint8_t b) {
    static constexpr uint8_t kLut[16] = {
        0x0, 0x8, 0x4, 0xc, 0x2, 0xa, 0x6, 0xe,
        0x1, 0x9, 0x5, 0xd, 0x3, 0xb, 0x7, 0xf
    };
    return static_cast<uint8_t>((kLut[b & 0x0f] << 4) | kLut[b >> 4]);
}

uint8_t r820tXtalCapReg10(uint8_t xtalCap0p, bool isR828d) {
    // Linux r820t.c lines 2068-2071 & 510-516:
    // CHIP_R820T / R820T2 uses XTAL_HIGH_CAP_0P (xtal_cap0p | 0x00).
    // R828D uses XTAL_LOW_CAP_0P (xtal_cap0p | 0x08).
    return static_cast<uint8_t>(xtalCap0p | (isR828d ? 0x08u : 0x00u));
}

void dvbtDiagReset(const std::string& header) {
    std::lock_guard<std::mutex> lock(diagLogMu());
    std::ofstream out(configDir() / "dvbt_diag.log", std::ios::trunc);
    if (!out) return;
    out << "[" << diagTimestamp() << "] === " << header << " ===\n";
}

void dvbtDiagLog(const std::string& line) {
    std::lock_guard<std::mutex> lock(diagLogMu());
    std::ofstream out(configDir() / "dvbt_diag.log", std::ios::app);
    if (!out) return;
    out << "[" << diagTimestamp() << "] " << line << "\n";
}

uint32_t r820tDvbtIfFreqHz(int bandwidthHz) {
    const int bwMhz = (bandwidthHz + 500000) / 1000000;
    if (bwMhz <= 6) return 3570000u;
    return 4570000u;  // 7 MHz (second table in r820t.c) and 8 MHz both use 4570 kHz
}

R820tPllParams r820tCalcPll(uint32_t loFreqHz, uint32_t xtalHz, uint8_t vcoFineTune) {
    R820tPllParams out{};
    const uint32_t freqKhz = loFreqHz / 1000u;
    const uint32_t pllRef = xtalHz / 1000u;
    constexpr uint32_t kVcoMin = 1770000u;
    constexpr uint32_t kVcoMax = kVcoMin * 2u;

    uint8_t mixDiv = 2;
    uint8_t divNum = 0;
    while (mixDiv <= 64) {
        if ((freqKhz * mixDiv >= kVcoMin) && (freqKhz * mixDiv < kVcoMax)) {
            uint8_t divBuf = mixDiv;
            while (divBuf > 2) {
                divBuf >>= 1;
                ++divNum;
            }
            break;
        }
        mixDiv <<= 1;
    }

    if (vcoFineTune > kR820tVcoPowerRef && divNum > 0) {
        --divNum;
    } else if (vcoFineTune < kR820tVcoPowerRef) {
        ++divNum;
    }

    const uint32_t vcoFreq = freqKhz * mixDiv;
    uint32_t nint = vcoFreq / (2u * pllRef);
    uint32_t vcoFra = vcoFreq - 2u * pllRef * nint;

    // Boundary spur prevention (exact r820t.c logic)
    if (vcoFra < pllRef / 64u) {
        vcoFra = 0;
    } else if (vcoFra > pllRef * 127u / 64u) {
        vcoFra = 0;
        ++nint;
    } else if ((vcoFra > pllRef * 127u / 128u) && (vcoFra < pllRef)) {
        vcoFra = pllRef * 127u / 128u;
    } else if ((vcoFra > pllRef) && (vcoFra < pllRef * 129u / 128u)) {
        vcoFra = pllRef * 129u / 128u;
    }

    const uint8_t ni = static_cast<uint8_t>((nint - 13u) / 4u);
    const uint8_t si = static_cast<uint8_t>(nint - 4u * ni - 13u);

    uint16_t sdm = 0;
    uint16_t nSdm = 2;
    const bool pwSdm = (vcoFra == 0);
    while (vcoFra > 1u) {
        if (vcoFra > (2u * pllRef / nSdm)) {
            sdm = static_cast<uint16_t>(sdm + 32768u / (nSdm / 2u));
            vcoFra -= 2u * pllRef / nSdm;
            if (nSdm >= 0x8000u) break;
        }
        nSdm <<= 1;
    }

    out.mixDiv = mixDiv;
    out.divNum = divNum;
    out.nint = static_cast<uint8_t>(nint);
    out.ni = ni;
    out.si = si;
    out.sdm = sdm;
    out.pwSdm = pwSdm;
    return out;
}

// ---------------------------------------------------------------------------
// MPEG-2 TS 188-byte sync-byte aligner
// ---------------------------------------------------------------------------

void TsPacketAligner::reset() {
    buf_.clear();
    synced_ = false;
}

void TsPacketAligner::push(const uint8_t* data, size_t len, std::vector<uint8_t>& out) {
    if (!data || len == 0) return;
    buf_.insert(buf_.end(), data, data + len);

    size_t pos = 0;
    while (pos < buf_.size()) {
        if (!synced_) {
            // Require two consecutive 0x47 sync bytes 188 bytes apart to lock alignment.
            if (buf_.size() - pos < kPacketSize + 1) break;
            size_t found = buf_.size();
            for (size_t i = pos; i + kPacketSize < buf_.size(); ++i) {
                if (buf_[i] == 0x47 && buf_[i + kPacketSize] == 0x47) {
                    found = i;
                    break;
                }
            }
            if (found == buf_.size()) {
                // Keep at most kPacketSize trailing bytes in case a sync spans the boundary.
                pos = buf_.size() - kPacketSize;
                break;
            }
            pos = found;
            synced_ = true;
        }

        if (buf_.size() - pos < kPacketSize) break;
        if (buf_[pos] != 0x47) {
            synced_ = false;
            continue;
        }
        out.insert(out.end(), buf_.begin() + static_cast<std::ptrdiff_t>(pos),
                   buf_.begin() + static_cast<std::ptrdiff_t>(pos + kPacketSize));
        pos += kPacketSize;
    }

    if (pos > 0) {
        buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(pos));
    }
    if (buf_.size() > kPacketSize * 64) {
        buf_.clear();
        synced_ = false;
    }
}

// ---------------------------------------------------------------------------
// libusb-1.0 hardware implementation
// ---------------------------------------------------------------------------

#ifdef NESDR_HAS_LIBUSB

namespace {

std::atomic<int> gActiveUsbDvbtCount{0};
std::mutex gUsbLifecycleMu;
std::string gActiveDeviceName;

bool probeUsbDevice(bool& accessible, std::string& deviceName) {
    accessible = false;
    deviceName.clear();

    libusb_context* ctx = nullptr;
    if (libusb_init(&ctx) != 0 || !ctx) return false;

    libusb_device** list = nullptr;
    const ssize_t count = libusb_get_device_list(ctx, &list);
    if (count > 0 && list) {
        const auto& ids = rtl2832UsbIds();
        libusb_device* preferred = nullptr;
        uint16_t foundVid = 0, foundPid = 0;

        for (const auto& id : ids) {
            for (ssize_t i = 0; i < count; ++i) {
                libusb_device_descriptor desc{};
                if (libusb_get_device_descriptor(list[i], &desc) != 0) continue;
                if (desc.idVendor == id.first && desc.idProduct == id.second) {
                    preferred = list[i];
                    foundVid = desc.idVendor;
                    foundPid = desc.idProduct;
                    break;
                }
            }
            if (preferred) break;
        }

        if (preferred) {
            libusb_device_handle* handle = nullptr;
            const int rc = libusb_open(preferred, &handle);
            if (rc == 0 && handle) {
                accessible = true;
                char prod[128] = {};
                libusb_device_descriptor desc{};
                if (libusb_get_device_descriptor(preferred, &desc) == 0 && desc.iProduct > 0) {
                    libusb_get_string_descriptor_ascii(handle, desc.iProduct,
                                                       reinterpret_cast<unsigned char*>(prod), sizeof(prod) - 1);
                }
                const char* tag =
#ifdef _WIN32
                    " (WinUSB)";
#else
                    " (libusb)";
#endif
                if (prod[0] != '\0') {
                    deviceName = std::string(prod) + tag;
                } else {
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "RTL2832U %04x:%04x%s", foundVid, foundPid, tag);
                    deviceName = buf;
                }
                libusb_close(handle);
            }
        }
        libusb_free_device_list(list, 1);
    }

    libusb_exit(ctx);
    return accessible;
}

}  // namespace

bool rtl2832uUsbDevicePresent(bool forceRefresh) {
    static std::mutex cacheMu;
    static std::chrono::steady_clock::time_point lastCheck{};
    static bool cachedPresent = false;
    static std::string cachedName;

    // Never call libusb_open() while Rtl2832uUsbDvbt owns the WinUSB handle
    // (WinUSB is strictly single-opener and concurrent opens fail/disrupt transfers).
    if (gActiveUsbDvbtCount.load() > 0) {
        return true;
    }

    std::lock_guard<std::mutex> lock(cacheMu);
    const auto now = std::chrono::steady_clock::now();
    if (!forceRefresh && lastCheck.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - lastCheck).count() < 600) {
        return cachedPresent;
    }

    std::unique_lock<std::mutex> lifeLock(gUsbLifecycleMu, std::try_to_lock);
    if (!lifeLock.owns_lock() || gActiveUsbDvbtCount.load() > 0) {
        return gActiveUsbDvbtCount.load() > 0 ? true : cachedPresent;
    }

    bool ok = false;
    std::string name;
    probeUsbDevice(ok, name);
    cachedPresent = ok;
    cachedName = std::move(name);
    lastCheck = now;
    return cachedPresent;
}

std::string rtl2832uUsbDeviceName() {
    const char* fallbackName =
#ifdef _WIN32
        "RTL2832U (WinUSB)";
#else
        "RTL2832U (libusb)";
#endif
    if (gActiveUsbDvbtCount.load() > 0) {
        std::lock_guard<std::mutex> lock(gUsbLifecycleMu);
        if (!gActiveDeviceName.empty()) return gActiveDeviceName;
        return fallbackName;
    }
    std::lock_guard<std::mutex> lock(gUsbLifecycleMu);
    if (gActiveUsbDvbtCount.load() > 0) {
        return gActiveDeviceName.empty() ? fallbackName : gActiveDeviceName;
    }
    bool ok = false;
    std::string name;
    probeUsbDevice(ok, name);
    return ok ? name : std::string();
}

struct Rtl2832uUsbDvbt::Impl {
    libusb_context* ctx = nullptr;
    libusb_device_handle* dev = nullptr;
    std::mutex usbMu;

    uint32_t xtalHz = kDefaultXtalHz;
    uint8_t tunerI2cAddr = 0x1a;  // R820T default (0x34 >> 1)
    bool isR828d = false;

    // R820T shadow state
    uint8_t r820tRegs[kR820tNumRegs]{};
    uint32_t intFreqHz = 4570000u;
    uint8_t filCalCode = 0;
    int lastBwMhz = -1;
    bool r820tInitialized = false;
    bool r820tHasLock = false;
    bool demodInitialized = false;

    // -----------------------------------------------------------------------
    // USB control transfer helpers (exact rtl28xxu.c)
    // -----------------------------------------------------------------------

    int ctrlMsg(uint16_t value, uint16_t index, uint8_t* data, uint16_t size) {
        std::lock_guard<std::mutex> lock(usbMu);
        if (!dev) return LIBUSB_ERROR_NO_DEVICE;
        const bool isWrite = (index & 0x0010u) != 0;
        const uint8_t reqType = static_cast<uint8_t>(
            static_cast<unsigned>(LIBUSB_REQUEST_TYPE_VENDOR) |
            static_cast<unsigned>(LIBUSB_RECIPIENT_DEVICE) |
            static_cast<unsigned>(isWrite ? LIBUSB_ENDPOINT_OUT : LIBUSB_ENDPOINT_IN));
        const int rc = libusb_control_transfer(dev, reqType, 0, value, index, data, size, 1000);
        if (rc < 0) return rc;
        return 0;
    }

    int wrRegs(uint16_t reg, const uint8_t* val, uint16_t len) {
        uint8_t tmp[32];
        if (len > sizeof(tmp)) return LIBUSB_ERROR_INVALID_PARAM;
        std::memcpy(tmp, val, len);
        const uint16_t idx = (reg < 0x3000) ? kCmdUsbWr : kCmdSysWr;
        return ctrlMsg(reg, idx, tmp, len);
    }

    int rdRegs(uint16_t reg, uint8_t* val, uint16_t len) {
        const uint16_t idx = (reg < 0x3000) ? kCmdUsbRd : kCmdSysRd;
        return ctrlMsg(reg, idx, val, len);
    }

    int wrReg(uint16_t reg, uint8_t val) { return wrRegs(reg, &val, 1); }
    int rdReg(uint16_t reg, uint8_t* val) { return rdRegs(reg, val, 1); }

    int wrRegMask(uint16_t reg, uint8_t val, uint8_t mask) {
        if (mask != 0xff) {
            uint8_t tmp = 0;
            const int rc = rdReg(reg, &tmp);
            if (rc != 0) return rc;
            val = static_cast<uint8_t>((tmp & ~mask) | (val & mask));
        }
        return wrReg(reg, val);
    }

    // -----------------------------------------------------------------------
    // Integrated RTL2832 demodulator register access (exact rtl2832.c)
    // -----------------------------------------------------------------------

    int demodBulkRead(uint16_t addr, uint8_t* out, uint16_t len) {
        return ctrlMsg(rtl2832DemodCtrlValue(addr), rtl2832DemodCtrlIndex(addr, false), out, len);
    }

    int demodBulkWrite(uint16_t addr, const uint8_t* in, uint16_t len) {
        uint8_t tmp[32];
        if (len > sizeof(tmp)) return LIBUSB_ERROR_INVALID_PARAM;
        std::memcpy(tmp, in, len);
        return ctrlMsg(rtl2832DemodCtrlValue(addr), rtl2832DemodCtrlIndex(addr, true), tmp, len);
    }

    int demodUpdateBits(uint16_t addr, uint8_t mask, uint8_t val) {
        uint8_t cur = 0;
        int rc = demodBulkRead(addr, &cur, 1);
        if (rc != 0) return rc;
        const uint8_t next = static_cast<uint8_t>((cur & ~mask) | (val & mask));
        return demodBulkWrite(addr, &next, 1);
    }

    int rdDemodReg(DvbtRegBit reg, uint32_t& val) {
        const RegEntry& e = kDemodRegs[reg];
        const uint8_t len = static_cast<uint8_t>((e.msb >> 3) + 1);
        uint8_t reading[4]{};
        const int rc = demodBulkRead(e.startAddr, reading, len);
        if (rc != 0) return rc;
        val = rtl2832UnpackDemodField(reading, e.msb, e.lsb);
        return 0;
    }

    int wrDemodReg(DvbtRegBit reg, uint32_t val) {
        const RegEntry& e = kDemodRegs[reg];
        const uint8_t len = static_cast<uint8_t>((e.msb >> 3) + 1);
        uint8_t buf[4]{};
        int rc = demodBulkRead(e.startAddr, buf, len);
        if (rc != 0) return rc;
        rtl2832PackDemodField(buf, e.msb, e.lsb, val);
        return demodBulkWrite(e.startAddr, buf, len);
    }

    int i2cGateCtrl(bool openGate) {
        return demodUpdateBits(0x101, 0x08, openGate ? 0x08 : 0x00);
    }

    // -----------------------------------------------------------------------
    // R820T I2C access & shadow registers (exact r820t.c)
    // -----------------------------------------------------------------------

    void r820tShadowStore(uint8_t reg, const uint8_t* val, size_t len) {
        int r = static_cast<int>(reg) - static_cast<int>(kR820tShadowStart);
        int n = static_cast<int>(len);
        const uint8_t* src = val;
        if (r < 0) {
            n += r;
            src -= r;
            r = 0;
        }
        if (n <= 0) return;
        if (r + n > static_cast<int>(kR820tNumRegs)) {
            n = static_cast<int>(kR820tNumRegs) - r;
        }
        std::memcpy(&r820tRegs[r], src, static_cast<size_t>(n));
    }

    int r820tWrite(uint8_t reg, const uint8_t* val, size_t len) {
        r820tShadowStore(reg, val, len);
        // rtl2832u_r820t_config uses max_i2c_msg_len = 2 (1 reg + 1 data byte)
        for (size_t i = 0; i < len; ++i) {
            uint8_t byte = val[i];
            const uint16_t value = static_cast<uint16_t>(
                (static_cast<uint16_t>(reg + i) << 8) | static_cast<uint16_t>(tunerI2cAddr << 1));
            int rc = ctrlMsg(value, kCmdI2cWr, &byte, 1);
            if (rc == LIBUSB_ERROR_PIPE) {
                rc = ctrlMsg(value, kCmdI2cWr, &byte, 1);
            }
            if (rc != 0) return rc;
        }
        return 0;
    }

    int r820tWriteReg(uint8_t reg, uint8_t val) { return r820tWrite(reg, &val, 1); }

    int r820tWriteRegMask(uint8_t reg, uint8_t val, uint8_t mask) {
        const int idx = static_cast<int>(reg) - static_cast<int>(kR820tShadowStart);
        if (idx < 0 || idx >= static_cast<int>(kR820tNumRegs)) return LIBUSB_ERROR_INVALID_PARAM;
        const uint8_t next = static_cast<uint8_t>((r820tRegs[idx] & ~mask) | (val & mask));
        return r820tWriteReg(reg, next);
    }

    int r820tRead(uint8_t reg, uint8_t* out, uint16_t len) {
        uint8_t raw[16]{};
        if (len > sizeof(raw)) return LIBUSB_ERROR_INVALID_PARAM;
        const uint16_t value = static_cast<uint16_t>(
            (static_cast<uint16_t>(reg) << 8) | static_cast<uint16_t>(tunerI2cAddr << 1));
        int rc = ctrlMsg(value, kCmdI2cRd, raw, len);
        if (rc == LIBUSB_ERROR_PIPE) {
            rc = ctrlMsg(value, kCmdI2cRd, raw, len);
        }
        if (rc != 0) return rc;
        for (uint16_t i = 0; i < len; ++i) {
            out[i] = r820tBitRev8(raw[i]);
        }
        return 0;
    }

    // -----------------------------------------------------------------------
    // R820T DVB-T tuner operations (exact r820t.c)
    // -----------------------------------------------------------------------

    int r820tInit() {
        std::memcpy(r820tRegs, kR820tInitArray, kR820tNumRegs);
        const int rc = r820tWrite(0x05, kR820tInitArray, kR820tNumRegs);
        if (rc == 0) {
            r820tInitialized = true;
            lastBwMhz = -1;
        }
        return rc;
    }

    int r820tStandby() {
        if (!r820tInitialized) return 0;
        const std::pair<uint8_t, uint8_t> seq[] = {
            {0x06, 0xb1}, {0x05, 0x03}, {0x07, 0x3a}, {0x08, 0x40},
            {0x09, 0xc0}, {0x0a, 0x36}, {0x0c, 0x35}, {0x0f, 0x68},
            {0x11, 0x03}, {0x17, 0xf4}, {0x19, 0x0c},
        };
        for (const auto& kv : seq) {
            const int rc = r820tWriteReg(kv.first, kv.second);
            if (rc != 0) return rc;
        }
        lastBwMhz = -1;
        return 0;
    }

    int r820tSetMux(uint32_t loFreqHz) {
        const uint32_t freqMhz = loFreqHz / 1000000u;
        constexpr size_t kCount = sizeof(kR820tFreqRanges) / sizeof(kR820tFreqRanges[0]);
        size_t idx = 0;
        for (idx = 0; idx + 1 < kCount; ++idx) {
            if (freqMhz < kR820tFreqRanges[idx + 1].freqMhz) break;
        }
        const R820tFreqRange& range = kR820tFreqRanges[idx];

        int rc = r820tWriteRegMask(0x17, range.openD, 0x08);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1a, range.rfMuxPloy, 0xc3);
        if (rc != 0) return rc;
        rc = r820tWriteReg(0x1b, range.tfC);
        if (rc != 0) return rc;
        // Exact Linux r820t.c: CHIP_R820T/R820T2 uses XTAL_HIGH_CAP_0P (xtal_cap0p | 0x00)
        rc = r820tWriteRegMask(0x10, r820tXtalCapReg10(range.xtalCap0p, isR828d), 0x0b);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x08, 0x00, 0x3f);
        if (rc != 0) return rc;
        return r820tWriteRegMask(0x09, 0x00, 0x3f);
    }

    int r820tSetPll(uint32_t loFreqHz) {
        int rc = r820tWriteRegMask(0x10, 0x00, 0x10);  // refdiv2 = 0
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1a, 0x00, 0x0c);  // pll autotune = 128 kHz
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x12, 0x80, 0xe0);  // VCO current = 100
        if (rc != 0) return rc;

        uint8_t data[5]{};
        rc = r820tRead(0x00, data, sizeof(data));
        if (rc != 0) return rc;

        const uint8_t vcoFineTune = isR828d ? kR820tVcoPowerRef : static_cast<uint8_t>((data[4] & 0x30) >> 4);
        const R820tPllParams pll = r820tCalcPll(loFreqHz, xtalHz, vcoFineTune);

        rc = r820tWriteRegMask(0x10, static_cast<uint8_t>(pll.divNum << 5), 0xe0);
        if (rc != 0) return rc;
        rc = r820tWriteReg(0x14, static_cast<uint8_t>(pll.ni + (pll.si << 6)));
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x12, pll.pwSdm ? 0x08 : 0x00, 0x08);
        if (rc != 0) return rc;
        rc = r820tWriteReg(0x16, static_cast<uint8_t>(pll.sdm >> 8));
        if (rc != 0) return rc;
        rc = r820tWriteReg(0x15, static_cast<uint8_t>(pll.sdm & 0xff));
        if (rc != 0) return rc;

        for (int i = 0; i < 2; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            rc = r820tRead(0x00, data, 3);
            if (rc != 0) return rc;
            if (data[2] & 0x40) break;
            if (i == 0) {
                rc = r820tWriteRegMask(0x12, 0x60, 0xe0);  // increase VCO current
                if (rc != 0) return rc;
            }
        }

        if (!(data[2] & 0x40)) {
            r820tHasLock = false;
            return 0;
        }

        r820tHasLock = true;
        // set pll autotune = 8 kHz
        return r820tWriteRegMask(0x1a, 0x08, 0x08);
    }

    int r820tSetTvStandardDvbt(int bwMhz) {
        uint32_t ifKhz = 4570;
        uint32_t filtCalLo = 68500;
        uint8_t hpCor = 0x0b;
        if (bwMhz <= 6) {
            ifKhz = 3570;
            filtCalLo = 56000;
            hpCor = 0x6b;
        } else if (bwMhz == 7) {
            ifKhz = 4570;
            filtCalLo = 63000;
            hpCor = 0x2a;
        } else {
            ifKhz = 4570;
            filtCalLo = 68500;
            hpCor = 0x0b;
        }
        constexpr uint8_t kFiltGain = 0x10;
        constexpr uint8_t kImgR = 0x00;
        constexpr uint8_t kFiltQ = 0x10;
        constexpr uint8_t kExtEnable = 0x60;
        constexpr uint8_t kLoopThrough = 0x00;
        constexpr uint8_t kLtAtt = 0x00;
        constexpr uint8_t kFltExtWidest = 0x00;
        constexpr uint8_t kPolyfilCur = 0x60;

        // Initialize shadow registers from r820t_init_array (exact r820t.c)
        std::memcpy(r820tRegs, kR820tInitArray, kR820tNumRegs);

        int rc = r820tWriteRegMask(0x0c, 0x00, 0x0f);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x13, kR820tVerNum, 0x3f);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1d, 0x00, 0x38);
        if (rc != 0) return rc;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));

        intFreqHz = ifKhz * 1000u;

        if (lastBwMhz != bwMhz) {
            for (int i = 0; i < 2; ++i) {
                rc = r820tWriteRegMask(0x0b, hpCor, 0x60);
                if (rc != 0) return rc;
                rc = r820tWriteRegMask(0x0f, 0x04, 0x04);  // cali clk = on
                if (rc != 0) return rc;
                rc = r820tWriteRegMask(0x10, 0x00, 0x03);  // xtal cap 0pF
                if (rc != 0) return rc;
                rc = r820tSetPll(filtCalLo * 1000u);
                if (rc != 0 || !r820tHasLock) return rc;
                rc = r820tWriteRegMask(0x0b, 0x10, 0x10);  // start trigger
                if (rc != 0) return rc;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                rc = r820tWriteRegMask(0x0b, 0x00, 0x10);  // stop trigger
                if (rc != 0) return rc;
                rc = r820tWriteRegMask(0x0f, 0x00, 0x04);  // cali clk = off
                if (rc != 0) return rc;
                uint8_t data[5]{};
                rc = r820tRead(0x00, data, sizeof(data));
                if (rc != 0) return rc;
                filCalCode = static_cast<uint8_t>(data[4] & 0x0f);
                if (filCalCode && filCalCode != 0x0f) break;
            }
            if (filCalCode == 0x0f) filCalCode = 0;
        }

        rc = r820tWriteRegMask(0x0a, static_cast<uint8_t>(kFiltQ | filCalCode), 0x1f);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x0b, hpCor, 0xef);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x07, kImgR, 0x80);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x06, kFiltGain, 0x30);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1e, kExtEnable, 0x60);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x05, kLoopThrough, 0x80);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1f, kLtAtt, 0x80);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x0f, kFltExtWidest, 0x80);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x19, kPolyfilCur, 0x60);
        if (rc != 0) return rc;

        lastBwMhz = bwMhz;
        return 0;
    }

    int r820tSysfreqSelDvbt(uint32_t freqHz) {
        uint8_t mixerTop = 0x24;
        uint8_t cpCur = 0x38;
        uint8_t divBufCur = 0x30;
        if (freqHz == 506000000u || freqHz == 666000000u || freqHz == 818000000u) {
            mixerTop = 0x14;
            cpCur = 0x28;
            divBufCur = 0x20;
        }
        constexpr uint8_t kLnaTop = 0xe5;
        constexpr uint8_t kLnaVthL = 0x53;
        constexpr uint8_t kMixerVthL = 0x75;
        constexpr uint8_t kLnaDischarge = 14;
        constexpr uint8_t kFilterCur = 0x40;

        int rc = r820tWriteRegMask(0x1d, kLnaTop, 0xc7);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1c, mixerTop, 0xf8);
        if (rc != 0) return rc;
        rc = r820tWriteReg(0x0d, kLnaVthL);
        if (rc != 0) return rc;
        rc = r820tWriteReg(0x0e, kMixerVthL);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x05, 0x00, 0x60);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x06, 0x00, 0x08);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x11, cpCur, 0x38);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x17, divBufCur, 0x30);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x0a, kFilterCur, 0x60);
        if (rc != 0) return rc;

        // Digital TV LNA AGC settle (exact r820t.c)
        rc = r820tWriteRegMask(0x1d, 0x00, 0x38);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1c, 0x00, 0x04);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x06, 0x00, 0x40);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1a, 0x30, 0x30);  // agc clk 250 Hz
        if (rc != 0) return rc;

        // Exact Linux r820t.c line 885: msleep(250) for LNA AGC settle
        std::this_thread::sleep_for(std::chrono::milliseconds(250));

        rc = r820tWriteRegMask(0x1d, 0x18, 0x38);  // LNA TOP = 3
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1c, mixerTop, 0x04);
        if (rc != 0) return rc;
        rc = r820tWriteRegMask(0x1e, kLnaDischarge, 0x1f);
        if (rc != 0) return rc;
        return r820tWriteRegMask(0x1a, 0x20, 0x30);  // agc clk 60 Hz
    }

    int r820tSetParams(uint32_t freqHz, int bandwidthHz) {
        int bwMhz = (bandwidthHz + 500000) / 1000000;
        if (bwMhz <= 0) bwMhz = 8;

        int rc = i2cGateCtrl(true);
        if (rc != 0) return rc;

        rc = r820tSetTvStandardDvbt(bwMhz);
        if (rc == 0) {
            const uint32_t loFreqHz = freqHz + intFreqHz;
            rc = r820tSetMux(loFreqHz);
            if (rc == 0) rc = r820tSetPll(loFreqHz);
            if (rc == 0 && r820tHasLock) rc = r820tSysfreqSelDvbt(freqHz);
        }

        i2cGateCtrl(false);
        return rc;
    }

    // -----------------------------------------------------------------------
    // RTL2832U power, USB endpoint, and COFDM demod init (exact rtl28xxu.c + rtl2832.c)
    // -----------------------------------------------------------------------

    int initHardware(std::string& err) {
        // 1. GPIO init (rtl2832u_read_config)
        if (wrRegMask(kSysGpioDir, 0x00, 0x40) != 0 ||
            wrRegMask(kSysGpioOutEn, 0x48, 0x48) != 0) {
            err = "Failed to initialize RTL2832U GPIO";
            return -1;
        }

        // 2. USB endpoint setup (exact Linux rtl28xxu_init — do NOT touch USB_EPA_CFG 0x2144)
        uint8_t sysctl0 = 0;
        if (rdReg(kUsbSysctl0, &sysctl0) != 0) {
            err = "Failed to read USB_SYSCTL_0";
            return -1;
        }
        sysctl0 |= 0x09;  // enable DMA and Full Packet Mode
        const uint8_t epaMaxpkt[4] = {0x00, 0x02, 0x00, 0x00};
        const uint8_t epaFifoCfg[4] = {0x14, 0x00, 0x00, 0x00};
        if (wrReg(kUsbSysctl0, sysctl0) != 0 ||
            wrRegs(kUsbEpaMaxpkt, epaMaxpkt, 4) != 0 ||
            wrRegs(kUsbEpaFifoCfg, epaFifoCfg, 4) != 0) {
            err = "Failed to configure RTL2832U USB bulk endpoint";
            return -1;
        }
        uint8_t epaCfg0 = 0;
        if (rdReg(kUsbEpaCfg, &epaCfg0) == 0 && epaCfg0 == 0x00) {
            const uint8_t defaultCfg[4] = {0xD1, 0x00, 0x00, 0x00};
            wrRegs(kUsbEpaCfg, defaultCfg, 4);
        }

        // 3. Power on + HARD RESET RTL2832 demodulator (rtl2832u_power_ctrl(1) + rtl28xxu_frontend_ctrl(1))
        //    CRITICAL: librtlsdr leaves the RTL2832 in SDR-bypass mode (0x019=0x05, 0x017=0x12,
        //    0x1b1=0x1b, 0x104 IF/RF AGC disabled). Pulsing SYS_DEMOD_CTL bit 5 (active-low reset)
        //    LOW then HIGH restores all RTL2832 demodulator registers to clean silicon DVB-T defaults.
        const uint8_t epaClear[2] = {0x00, 0x00};
        if (wrRegMask(kSysGpioOutVal, 0x08, 0x18) != 0 ||
            wrRegMask(kSysDemodCtl1, 0x00, 0x10) != 0 ||
            wrRegMask(kSysDemodCtl, 0x80, 0x80) != 0 ||  // enable PLL
            wrRegMask(kSysDemodCtl, 0x00, 0x20) != 0) {  // assert active-low demod hardware reset
            err = "Failed to assert RTL2832U demodulator reset";
            return -1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (wrRegMask(kSysDemodCtl, 0x20, 0x20) != 0) {  // release demod hardware reset
            err = "Failed to release RTL2832U demodulator reset";
            return -1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        if (wrRegMask(kSysDemodCtl, 0x48, 0x48) != 0 ||  // enable ADC
            wrRegs(kUsbEpaCtl, epaClear, 2) != 0) {
            err = "Failed to power up RTL2832U demodulator";
            return -1;
        }
        {
            std::lock_guard<std::mutex> lock(usbMu);
            libusb_clear_halt(dev, 0x81);
        }

        // 4. Explicitly disable raw SDR bypass mode (page 0 reg 0x19 = 0x00) and enable full
        //    unfiltered MPEG-2 TS output (0x061 bits 7..6 = 0xC0: TS enabled in reject-list mode
        //    with empty 4-byte PID mask 0x062..0x065 = 0). Clearing 0x061 bits 7..6 to 0x00 mutes
        //    the internal TS path completely on RTL2832U.
        const uint8_t zero = 0x00;
        const uint8_t zeroPidMask[4] = {0x00, 0x00, 0x00, 0x00};
        demodBulkWrite(0x019, &zero, 1);
        demodBulkWrite(0x062, zeroPidMask, 4);
        demodUpdateBits(0x061, 0xc0, 0xc0);

        // 5. Probe R820T / R820T2 / R828D tuner over I2C gate (rtl2832u_read_config)
        i2cGateCtrl(true);
        uint8_t idByte34 = 0;
        uint8_t idByte74 = 0;
        const int rc34 = ctrlMsg(0x0034, kCmdI2cRd, &idByte34, 1);
        int rc74 = -1;
        if (rc34 == 0 && idByte34 == 0x69) {
            tunerI2cAddr = 0x1a;
            isR828d = false;
        } else {
            rc74 = ctrlMsg(0x0074, kCmdI2cRd, &idByte74, 1);
            if (rc74 == 0 && idByte74 == 0x69) {
                tunerI2cAddr = 0x3a;
                isR828d = true;
            } else {
                // Default to R820T/R820T2 on NESDR SMArt v5
                tunerI2cAddr = 0x1a;
                isR828d = false;
            }
        }
        i2cGateCtrl(false);
        {
            char buf[192];
            std::snprintf(buf, sizeof(buf),
                          "initHardware: demod hard-reset OK, probe 0x34 rc=%d id=0x%02x, 0x74 rc=%d id=0x%02x -> tuner=0x%02x (%s)",
                          rc34, idByte34, rc74, idByte74, tunerI2cAddr, isR828d ? "R828D" : "R820T/R820T2");
            dvbtDiagLog(buf);
        }

        // 6. RTL2832 COFDM demodulator init (rtl2832_init)
        if (wrDemodReg(DVBT_SOFT_RST, 0x0) != 0) {
            err = "Failed to release RTL2832 soft reset";
            return -1;
        }
        for (const auto& rv : kRtl2832InitialRegs) {
            if (wrDemodReg(rv.reg, rv.value) != 0) {
                err = "Failed to write RTL2832 initial demod registers";
                return -1;
            }
        }
        for (const auto& rv : kRtl2832TunerInitR820t) {
            if (wrDemodReg(rv.reg, rv.value) != 0) {
                err = "Failed to write RTL2832 R820T demod registers";
                return -1;
            }
        }
        // Belt-and-suspenders: ensure automatic RF/IF AGC is active and not held/manual,
        // and internal TS output stays enabled in pass-all mode (0x061[7:6] = 11, mask = 0).
        wrDemodReg(DVBT_AAGC_HOLD, 0x0);
        wrDemodReg(DVBT_EN_RF_AGC, 0x1);
        wrDemodReg(DVBT_EN_IF_AGC, 0x1);
        wrDemodReg(DVBT_IF_AGC_MAN, 0x0);
        wrDemodReg(DVBT_RF_AGC_MAN, 0x0);
        demodBulkWrite(0x062, zeroPidMask, 4);
        demodUpdateBits(0x061, 0xc0, 0xc0);
        demodInitialized = true;

        // 7. R820T tuner init (r820t_init)
        i2cGateCtrl(true);
        const int r820Rc = r820tInit();
        i2cGateCtrl(false);
        if (r820Rc != 0) {
            err = std::string("Failed to initialize R820T tuner over I2C (") + libusb_error_name(r820Rc) + ")";
            dvbtDiagLog("initHardware FAILED: " + err);
            return -1;
        }

        dvbtDiagLog("initHardware: RTL2832 demod + R820T2 tuner init OK");
        return 0;
    }

    int setFrontend(uint32_t freqHz, int bandwidthHz, std::string& err) {
        if (r820tSetParams(freqHz, bandwidthHz) != 0) {
            err = "R820T tuner failed to program DVB-T frequency";
            return -1;
        }
        if (!r820tHasLock) {
            err = "R820T PLL did not lock";
            return -1;
        }

        // Program IF frequency (rtl2832_set_if)
        const uint32_t psetIffreq = rtl2832CalcPsetIffreq(intFreqHz, xtalHz);
        const uint32_t enBbin = (intFreqHz == 0) ? 1u : 0u;
        if (wrDemodReg(DVBT_EN_BBIN, enBbin) != 0 ||
            wrDemodReg(DVBT_PSET_IFFREQ, psetIffreq) != 0) {
            err = "Failed to set RTL2832 IF frequency";
            return -1;
        }

        // Write 32-byte bandwidth filter parameters (0x11c..0x13b)
        const int bwIdx = bwTableIndex(bandwidthHz);
        for (uint16_t j = 0; j < 32; ++j) {
            const uint8_t b = kRtl2832BwParams[bwIdx][j];
            if (demodBulkWrite(static_cast<uint16_t>(0x11c + j), &b, 1) != 0) {
                err = "Failed to write RTL2832 bandwidth parameters";
                return -1;
            }
        }

        // Resample & carrier frequency offset ratios
        const uint32_t resampRatio = rtl2832CalcRsampRatio(bandwidthHz, xtalHz);
        const uint32_t cfreqOffRatio = rtl2832CalcCfreqOffRatio(bandwidthHz, xtalHz);
        if (wrDemodReg(DVBT_RSAMP_RATIO, resampRatio) != 0 ||
            wrDemodReg(DVBT_CFREQ_OFF_RATIO, cfreqOffRatio) != 0) {
            err = "Failed to set RTL2832 resample ratios";
            return -1;
        }

        // Soft reset demodulator to start COFDM acquisition (rtl2832_set_frontend)
        if (wrDemodReg(DVBT_SOFT_RST, 0x1) != 0 ||
            wrDemodReg(DVBT_SOFT_RST, 0x0) != 0) {
            err = "Failed to soft-reset RTL2832 demodulator";
            return -1;
        }

        // Do NOT stall USB_EPA_CTL (0x10, 0x02) while bulkReaderLoop is active on EP 0x81;
        // upstream Linux rtl2832_set_frontend() leaves EPA running and openAndTune() flushes tsQueue_.
        return 0;
    }

    bool readStatus(Rtl2832uDvbtStats& out) {
        out = Rtl2832uDvbtStats{};
        if (!dev || !demodInitialized) return false;

        uint32_t fsm = 0;
        if (rdDemodReg(DVBT_FSM_STAGE, fsm) != 0) return false;
        out.fsmStage = static_cast<uint8_t>(fsm);
        if (fsm == 11) {
            out.hasSignal = true;
            out.hasCarrier = true;
            out.hasViterbi = true;
            out.hasSync = true;
            out.hasLock = true;
        } else if (fsm == 10) {
            out.hasSignal = true;
            out.hasCarrier = true;
            out.hasViterbi = true;
        } else if (fsm >= 7) {
            out.hasSignal = true;
            out.hasCarrier = true;
        }

        // Digital AGC -> signal strength (rtl2832_read_status)
        if (out.hasSignal) {
            uint8_t dagc = 0;
            if (demodBulkRead(0x305, &dagc, 1) == 0) {
                const uint8_t inv = static_cast<uint8_t>(~dagc);
                // Map 0..255 to approximate -95..-25 dBm display range
                out.signalDb = -95.0f + (static_cast<float>(inv) / 255.0f) * 70.0f;
            }
        }

        // CNR / SNR in dB (exact rtl2832_read_status constant table)
        if (out.hasViterbi) {
            static constexpr uint32_t kCnrConst[3][4] = {
                {85387325u, 85387325u, 85387325u, 85387325u},
                {86676178u, 86676178u, 87167949u, 87795660u},
                {87659938u, 87659938u, 87885178u, 88241743u},
            };
            uint8_t tps = 0;
            uint8_t evmBuf[2]{};
            if (demodBulkRead(0x33c, &tps, 1) == 0 && demodBulkRead(0x40c, evmBuf, 2) == 0) {
                const unsigned constellation = (tps >> 2) & 0x03u;
                const unsigned hierarchy = (tps >> 4) & 0x07u;
                const uint16_t evm = static_cast<uint16_t>((evmBuf[0] << 8) | evmBuf[1]);
                if (constellation < 3 && hierarchy < 4 && evm > 0) {
                    const double c = static_cast<double>(kCnrConst[constellation][hierarchy]) / 16777216.0;
                    const double snr = (c - std::log10(static_cast<double>(evm))) * 10.0;
                    out.snrDb = static_cast<float>(std::clamp(snr, 0.0, 45.0));
                }
            }
        }

        // BER (rtl2832_read_status)
        if (out.hasLock) {
            uint8_t berBuf[2]{};
            if (demodBulkRead(0x34e, berBuf, 2) == 0) {
                out.ber = static_cast<uint32_t>((berBuf[0] << 8) | berBuf[1]);
            }
        }

        return true;
    }

    void powerDown() {
        if (!dev) return;
        if (r820tInitialized) {
            i2cGateCtrl(true);
            r820tStandby();
            i2cGateCtrl(false);
        }
        if (demodInitialized) {
            wrDemodReg(DVBT_SOFT_RST, 0x1);
        }
        wrRegMask(kSysDemodCtl, 0x00, 0x48);  // disable ADC
        wrRegMask(kSysGpioOutVal, 0x10, 0x10);
        wrRegMask(kSysDemodCtl, 0x00, 0x80);  // disable PLL
        const uint8_t epaStop[2] = {0x10, 0x02};
        wrRegs(kUsbEpaCtl, epaStop, 2);
        demodInitialized = false;
        r820tInitialized = false;
    }
};

Rtl2832uUsbDvbt::Rtl2832uUsbDvbt() : impl_(new Impl()) {}

Rtl2832uUsbDvbt::~Rtl2832uUsbDvbt() {
    close();
    delete impl_;
    impl_ = nullptr;
}

bool Rtl2832uUsbDvbt::openAndTune(double centerHz, int bandwidthHz, const std::function<bool()>& cancelled) {
    setError({});
    {
        std::lock_guard<std::mutex> lock(statsMu_);
        lastTuneStats_ = Rtl2832uDvbtStats{};
    }

    {
        std::lock_guard<std::mutex> opLock(opMu_);
        if (!open_.load()) {
            std::lock_guard<std::mutex> lifeLock(gUsbLifecycleMu);
            if (libusb_init(&impl_->ctx) != 0 || !impl_->ctx) {
                setError("Could not initialize libusb-1.0");
                dvbtDiagLog("openAndTune FAILED: Could not initialize libusb-1.0");
                return false;
            }

            libusb_device** list = nullptr;
            const ssize_t count = libusb_get_device_list(impl_->ctx, &list);
            libusb_device* chosen = nullptr;
            uint16_t foundVid = 0, foundPid = 0;
            if (count > 0 && list) {
                for (const auto& id : rtl2832UsbIds()) {
                    for (ssize_t i = 0; i < count; ++i) {
                        libusb_device_descriptor desc{};
                        if (libusb_get_device_descriptor(list[i], &desc) != 0) continue;
                        if (desc.idVendor == id.first && desc.idProduct == id.second) {
                            chosen = list[i];
                            foundVid = desc.idVendor;
                            foundPid = desc.idProduct;
                            break;
                        }
                    }
                    if (chosen) break;
                }
                if (chosen) {
                    const int rc = libusb_open(chosen, &impl_->dev);
                    if (rc != 0) {
                        setError(std::string("Could not open RTL2832U via WinUSB/libusb: ") + libusb_error_name(rc));
                        dvbtDiagLog("libusb_open FAILED: " + lastError());
                        impl_->dev = nullptr;
                    } else {
                        char prod[128] = {};
                        libusb_device_descriptor desc{};
                        if (libusb_get_device_descriptor(chosen, &desc) == 0 && desc.iProduct > 0) {
                            libusb_get_string_descriptor_ascii(impl_->dev, desc.iProduct,
                                                               reinterpret_cast<unsigned char*>(prod), sizeof(prod) - 1);
                        }
                        const char* tag =
#ifdef _WIN32
                            " (WinUSB)";
#else
                            " (libusb)";
#endif
                        if (prod[0] != '\0') {
                            gActiveDeviceName = std::string(prod) + tag;
                        } else {
                            char buf[64];
                            std::snprintf(buf, sizeof(buf), "RTL2832U %04x:%04x%s", foundVid, foundPid, tag);
                            gActiveDeviceName = buf;
                        }
                    }
                } else {
                    setError("No NESDR/RTL2832U dongle found on WinUSB — run Zadig to install WinUSB");
                    dvbtDiagLog("openAndTune FAILED: " + lastError());
                }
                libusb_free_device_list(list, 1);
            } else {
                setError("No USB devices found");
                dvbtDiagLog("openAndTune FAILED: No USB devices found");
            }

            if (!impl_->dev) {
                libusb_exit(impl_->ctx);
                impl_->ctx = nullptr;
                return false;
            }

#ifndef _WIN32
            // Detach dvb_usb_rtl28xxu explicitly without auto-reattach so closing DVB-T
            // leaves the dongle ready for librtlsdr without kernel driver thrashing.
            for (int iface = 0; iface <= 1; ++iface) {
                if (libusb_kernel_driver_active(impl_->dev, iface) == 1) {
                    libusb_detach_kernel_driver(impl_->dev, iface);
                }
            }
#endif
            const int claimRc = libusb_claim_interface(impl_->dev, 0);
            if (claimRc != 0) {
                setError(std::string("Could not claim RTL2832U USB interface 0: ") + libusb_error_name(claimRc));
                dvbtDiagLog("libusb_claim_interface(0) FAILED: " + lastError());
                libusb_close(impl_->dev);
                impl_->dev = nullptr;
                libusb_exit(impl_->ctx);
                impl_->ctx = nullptr;
                return false;
            }

            gActiveUsbDvbtCount.fetch_add(1);

            std::string initErr;
            if (impl_->initHardware(initErr) != 0) {
                setError(initErr);
                dvbtDiagLog("initHardware FAILED: " + initErr);
                libusb_release_interface(impl_->dev, 0);
                libusb_close(impl_->dev);
                impl_->dev = nullptr;
                libusb_exit(impl_->ctx);
                impl_->ctx = nullptr;
                gActiveUsbDvbtCount.fetch_sub(1);
                return false;
            }

            open_ = true;
            readerStop_ = false;
            readerThread_ = std::thread([this] { bulkReaderLoop(); });
        }

    }

    // Try nominal center frequency first; if carrier is detected (FSM >= 7) but full lock
    // is not reached, also try the standard +/-166.667 kHz DVB-T channel offsets (used on
    // UK Freeview multiplexes to avoid co-channel interference).
    const double offsetsHz[3] = {0.0, 166667.0, -166667.0};
    Rtl2832uDvbtStats best{};

    for (int attempt = 0; attempt < 3; ++attempt) {
        if (cancelled && cancelled()) return false;
        if (attempt > 0 && best.fsmStage < 7) break;

        const double tryHz = centerHz + offsetsHz[attempt];
        {
            std::lock_guard<std::mutex> opLock(opMu_);
            if (!open_.load() || !impl_) return false;
            tuning_ = true;

            const uint32_t freqHz = static_cast<uint32_t>(std::llround(tryHz));
            std::string tuneErr;
            if (impl_->setFrontend(freqHz, bandwidthHz, tuneErr) != 0) {
                tuning_ = false;
                setError(tuneErr);
                char buf[192];
                std::snprintf(buf, sizeof(buf), "setFrontend(%.3f MHz, %d Hz) FAILED: %s",
                              tryHz / 1e6, bandwidthHz, tuneErr.c_str());
                dvbtDiagLog(buf);
                return false;
            }

            {
                std::lock_guard<std::mutex> lock(tsMu_);
                { tsQueue_.clear(); tsQueueHead_ = 0; }
            }
            tsBytesReceived_ = 0;
            rawBytesReceived_ = 0;
            alignerReset_ = true;
            tuning_ = false;

            tunedHz_ = tryHz;
            tunedBwHz_ = bandwidthHz;
        }

        const auto t0 = std::chrono::steady_clock::now();
        const auto noCarrierDeadline = t0 + std::chrono::milliseconds(900);
        const auto fullLockDeadline = t0 + std::chrono::milliseconds(attempt == 0 ? 2200 : 1800);
        Rtl2832uDvbtStats attemptBest{};

        while (std::chrono::steady_clock::now() < fullLockDeadline) {
            if (cancelled && cancelled()) return false;
            Rtl2832uDvbtStats st{};
            bool ok = false;
            {
                std::lock_guard<std::mutex> opLock(opMu_);
                if (open_.load() && impl_) ok = impl_->readStatus(st);
            }
            if (ok) {
                if (st.fsmStage >= attemptBest.fsmStage) attemptBest = st;
                if (st.fsmStage >= best.fsmStage) best = st;
                if (st.hasLock) {
                    std::lock_guard<std::mutex> lock(statsMu_);
                    lastTuneStats_ = st;
                    char buf[192];
                    std::snprintf(buf, sizeof(buf),
                                  "LOCK %.3f MHz (off=%+.0f kHz): FSM=%u sig=%.1f dBm snr=%.1f dB filCal=%u if=%u Hz",
                                  tryHz / 1e6, offsetsHz[attempt] / 1e3, st.fsmStage, st.signalDb, st.snrDb,
                                  impl_->filCalCode, impl_->intFreqHz);
                    dvbtDiagLog(buf);
                    return true;
                }
            }
            if (attemptBest.fsmStage < 7 && std::chrono::steady_clock::now() >= noCarrierDeadline) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
    }

    {
        std::lock_guard<std::mutex> lock(statsMu_);
        lastTuneStats_ = best;
    }
    {
        char buf[192];
        std::snprintf(buf, sizeof(buf),
                      "NO_LOCK %.3f MHz: maxFSM=%u sig=%.1f dBm snr=%.1f dB pllLock=%d filCal=%u ts=%llu",
                      centerHz / 1e6, best.fsmStage, best.signalDb, best.snrDb,
                      impl_->r820tHasLock ? 1 : 0, impl_->filCalCode,
                      static_cast<unsigned long long>(tsBytesReceived_.load()));
        dvbtDiagLog(buf);
    }
    return false;
}

void Rtl2832uUsbDvbt::close() {
    readerStop_ = true;
    if (readerThread_.joinable()) readerThread_.join();

    std::lock_guard<std::mutex> opLock(opMu_);
    const bool wasOpen = open_.exchange(false);

    if (impl_) {
        std::lock_guard<std::mutex> lifeLock(gUsbLifecycleMu);
        if (impl_->dev) {
            impl_->powerDown();
            libusb_release_interface(impl_->dev, 0);
            libusb_close(impl_->dev);
            impl_->dev = nullptr;
            if (wasOpen) gActiveUsbDvbtCount.fetch_sub(1);
        }
        if (impl_->ctx) {
            libusb_exit(impl_->ctx);
            impl_->ctx = nullptr;
        }
    }

    {
        std::lock_guard<std::mutex> lock(tsMu_);
        { tsQueue_.clear(); tsQueueHead_ = 0; }
    }
    tsCv_.notify_all();
    tunedHz_ = 0.0;
    tunedBwHz_ = 0;
}

bool Rtl2832uUsbDvbt::readStats(Rtl2832uDvbtStats& out) {
    if (!open_.load() || !impl_) return false;
    // Never block the 60 Hz GUI thread or interleave demod reads into an active setFrontend/I2C transfer.
    std::unique_lock<std::mutex> opLock(opMu_, std::try_to_lock);
    if (!opLock.owns_lock() || !open_.load() || !impl_) return false;
    return impl_->readStatus(out);
}

Rtl2832uDvbtStats Rtl2832uUsbDvbt::lastTuneStats() const {
    std::lock_guard<std::mutex> lock(statsMu_);
    return lastTuneStats_;
}

#ifdef __linux__
namespace {
// Linux: keep several bulk reads queued at all times. With one synchronous
// libusb_bulk_transfer at a time there is a gap between transfers, and the
// RTL2832U EPA FIFO can overflow, which shows up as bursts of TS packets with
// the transport-error (TEI) bit set and a broken picture.
constexpr int kAsyncTransfers = 12;
constexpr int kAsyncBufBytes = 32 * 1024;

struct AsyncBulkState {
    Rtl2832uUsbDvbt* self = nullptr;
    TsPacketAligner aligner;
    std::vector<uint8_t> aligned;
    int inFlight = 0;
    bool stopping = false;
    bool fatal = false;
    int errLogCount = 0;
};


}  // namespace

void Rtl2832uUsbDvbt::onAsyncBulk(void* transfer) {
    libusb_transfer* xfer = static_cast<libusb_transfer*>(transfer);
    auto* st = static_cast<AsyncBulkState*>(xfer->user_data);
    Rtl2832uUsbDvbt* self = st->self;
    const bool usable = xfer->status == LIBUSB_TRANSFER_COMPLETED ||
                        (xfer->status == LIBUSB_TRANSFER_TIMED_OUT && xfer->actual_length > 0);
    if (usable && xfer->actual_length > 0) {
        if (!self->tuning_.load()) {
            if (self->alignerReset_.exchange(false)) st->aligner.reset();
            self->rawBytesReceived_.fetch_add(static_cast<uint64_t>(xfer->actual_length));
            st->aligned.clear();
            st->aligner.push(xfer->buffer, static_cast<size_t>(xfer->actual_length), st->aligned);
            if (!st->aligned.empty()) {
                self->tsBytesReceived_.fetch_add(st->aligned.size());
                self->pushTsBytes(st->aligned.data(), st->aligned.size());
            }
        }
    } else if (xfer->status == LIBUSB_TRANSFER_NO_DEVICE) {
        self->setError("NESDR dongle disconnected");
        dvbtDiagLog("bulkReaderLoop: NESDR dongle disconnected (LIBUSB_TRANSFER_NO_DEVICE)");
        st->fatal = true;
    } else if (xfer->status == LIBUSB_TRANSFER_STALL) {
        if (st->errLogCount < 10) {
            ++st->errLogCount;
            dvbtDiagLog("bulkReaderLoop: stall on EP 0x81, clearing halt");
        }
        if (self->impl_ && self->impl_->dev) libusb_clear_halt(self->impl_->dev, 0x81);
        st->aligner.reset();
    } else if (xfer->status != LIBUSB_TRANSFER_COMPLETED && xfer->status != LIBUSB_TRANSFER_TIMED_OUT &&
               xfer->status != LIBUSB_TRANSFER_CANCELLED) {
        if (st->errLogCount < 10) {
            ++st->errLogCount;
            char buf[128];
            std::snprintf(buf, sizeof(buf), "bulkReaderLoop: async bulk transfer status=%d", static_cast<int>(xfer->status));
            dvbtDiagLog(buf);
        }
    }

    if (!st->stopping && !st->fatal && !self->readerStop_.load() && self->open_.load() &&
        xfer->status != LIBUSB_TRANSFER_CANCELLED) {
        if (libusb_submit_transfer(xfer) == 0) return;
    }
    --st->inFlight;
}

void Rtl2832uUsbDvbt::bulkReaderLoop() {
    AsyncBulkState st;
    st.self = this;
    st.aligned.reserve(kAsyncBufBytes + 188);
    std::vector<std::vector<uint8_t>> buffers(kAsyncTransfers, std::vector<uint8_t>(kAsyncBufBytes));
    std::vector<libusb_transfer*> xfers;
    for (int i = 0; i < kAsyncTransfers; ++i) {
        libusb_transfer* x = libusb_alloc_transfer(0);
        if (!x) break;
        libusb_fill_bulk_transfer(x, impl_->dev, 0x81, buffers[static_cast<size_t>(i)].data(), kAsyncBufBytes,
                                  reinterpret_cast<libusb_transfer_cb_fn>(&Rtl2832uUsbDvbt::onAsyncBulk), &st, 1000);
        xfers.push_back(x);
    }
    for (libusb_transfer* x : xfers) {
        if (libusb_submit_transfer(x) == 0) ++st.inFlight;
    }
    if (st.inFlight == 0) dvbtDiagLog("bulkReaderLoop: could not queue async bulk transfers");

    while (st.inFlight > 0) {
        if ((readerStop_.load() || !open_.load() || st.fatal) && !st.stopping) {
            st.stopping = true;
            for (libusb_transfer* x : xfers) libusb_cancel_transfer(x);
        }
        timeval tv{0, 100000};
        libusb_handle_events_timeout_completed(impl_->ctx, &tv, nullptr);
    }
    for (libusb_transfer* x : xfers) libusb_free_transfer(x);
}
#else
void Rtl2832uUsbDvbt::bulkReaderLoop() {
    std::vector<uint8_t> raw(16384);
    std::vector<uint8_t> aligned;
    aligned.reserve(16384);
    TsPacketAligner aligner;
    int errLogCount = 0;

    while (!readerStop_.load() && open_.load()) {
        if (alignerReset_.exchange(false)) {
            aligner.reset();
        }
        int transferred = 0;
        const int rc = libusb_bulk_transfer(impl_->dev, 0x81, raw.data(),
                                            static_cast<int>(raw.size()), &transferred, 200);
        if ((rc == 0 || rc == LIBUSB_ERROR_TIMEOUT) && transferred > 0) {
            if (tuning_.load()) continue;
            if (alignerReset_.exchange(false)) {
                aligner.reset();
            }
            rawBytesReceived_.fetch_add(static_cast<uint64_t>(transferred));
            aligned.clear();
            aligner.push(raw.data(), static_cast<size_t>(transferred), aligned);
            if (!aligned.empty()) {
                tsBytesReceived_.fetch_add(aligned.size());
                pushTsBytes(aligned.data(), aligned.size());
            }
        } else if (rc == LIBUSB_ERROR_TIMEOUT || rc == 0) {
            continue;
        } else if (rc == LIBUSB_ERROR_PIPE) {
            if (errLogCount < 10) {
                ++errLogCount;
                dvbtDiagLog("bulkReaderLoop: LIBUSB_ERROR_PIPE on EP 0x81, clearing halt");
            }
            std::lock_guard<std::mutex> lock(impl_->usbMu);
            if (impl_->dev) libusb_clear_halt(impl_->dev, 0x81);
            aligner.reset();
        } else if (rc == LIBUSB_ERROR_NO_DEVICE) {
            setError("NESDR dongle disconnected");
            dvbtDiagLog("bulkReaderLoop: NESDR dongle disconnected (LIBUSB_ERROR_NO_DEVICE)");
            break;
        } else {
            if (errLogCount < 10) {
                ++errLogCount;
                char buf[128];
                std::snprintf(buf, sizeof(buf), "bulkReaderLoop: bulk transfer error rc=%d (%s) xfer=%d",
                              rc, libusb_error_name(rc), transferred);
                dvbtDiagLog(buf);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
}

#endif

#else  // !NESDR_HAS_LIBUSB

bool rtl2832uUsbDevicePresent(bool) { return false; }
std::string rtl2832uUsbDeviceName() { return {}; }
Rtl2832uUsbDvbt::Rtl2832uUsbDvbt() = default;
Rtl2832uUsbDvbt::~Rtl2832uUsbDvbt() { close(); }
bool Rtl2832uUsbDvbt::openAndTune(double, int, const std::function<bool()>&) {
    setError("Built without libusb-1.0 support");
    return false;
}
void Rtl2832uUsbDvbt::close() { open_ = false; }
bool Rtl2832uUsbDvbt::readStats(Rtl2832uDvbtStats&) { return false; }
Rtl2832uDvbtStats Rtl2832uUsbDvbt::lastTuneStats() const { return {}; }
void Rtl2832uUsbDvbt::bulkReaderLoop() {}

#endif  // NESDR_HAS_LIBUSB

void Rtl2832uUsbDvbt::setError(const std::string& err) {
    std::lock_guard<std::mutex> lock(errMu_);
    lastError_ = err;
}

std::string Rtl2832uUsbDvbt::lastError() const {
    std::lock_guard<std::mutex> lock(errMu_);
    return lastError_;
}

void Rtl2832uUsbDvbt::pushTsBytes(const uint8_t* data, size_t len) {
    if (!data || len == 0) return;
#ifdef __linux__
    // Drop TS packets flagged with the transport-error indicator (TEI). Their
    // payload failed Reed-Solomon correction, and feeding them to FFmpeg breaks
    // the MPEG-2 picture. Clean packets pass through unchanged.
    std::vector<uint8_t> clean;
    {
        bool anyTei = false;
        for (size_t off = 0; off + 188 <= len; off += 188) {
            if (data[off] == 0x47 && (data[off + 1] & 0x80)) { anyTei = true; break; }
        }
        if (anyTei) {
            clean.reserve(len);
            for (size_t off = 0; off + 188 <= len; off += 188) {
                if (data[off] == 0x47 && (data[off + 1] & 0x80)) continue;
                clean.insert(clean.end(), data + off, data + off + 188);
            }
            const size_t tail = len % 188;
            if (tail) clean.insert(clean.end(), data + len - tail, data + len);
            data = clean.data();
            len = clean.size();
            if (len == 0) return;
        }
    }
#endif
    {
        std::lock_guard<std::mutex> lock(tsMu_);
        if (tsQueueHead_ > 0 && (tsQueueHead_ > 1024u * 1024u || tsQueueHead_ * 2 > tsQueue_.size())) {
            tsQueue_.erase(tsQueue_.begin(), tsQueue_.begin() + static_cast<std::ptrdiff_t>(tsQueueHead_));
            tsQueueHead_ = 0;
        }
        const size_t queued = tsQueue_.size() - tsQueueHead_;
        if (queued + len > kMaxQueueBytes) {
            const size_t drop = std::min(queued, (queued + len) - kMaxQueueBytes);
            // Keep drop aligned to 188-byte packet boundary
            tsQueueHead_ += (drop / 188u) * 188u;
        }
        tsQueue_.insert(tsQueue_.end(), data, data + len);
    }
    tsCv_.notify_one();
}

size_t Rtl2832uUsbDvbt::readTs(uint8_t* dst, size_t maxBytes, int timeoutMs) {
    if (!dst || maxBytes == 0) return 0;
    std::unique_lock<std::mutex> lock(tsMu_);
    if (tsQueue_.empty() && timeoutMs > 0) {
        tsCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                       [this] { return !tsQueue_.empty() || !open_.load(); });
    }
    const size_t avail = std::min(maxBytes, tsQueue_.size() - tsQueueHead_);
    if (avail > 0) {
        std::memcpy(dst, tsQueue_.data() + tsQueueHead_, avail);
        tsQueueHead_ += avail;
        if (tsQueueHead_ == tsQueue_.size()) {
            { tsQueue_.clear(); tsQueueHead_ = 0; }
            tsQueueHead_ = 0;
        }
    }
    return avail;
}

}  // namespace nesdr
