#include "decode/ft8_decoder.hpp"

extern "C" {
#include "common/monitor.h"
#include "ft8/constants.h"
#include "ft8/decode.h"
#include "ft8/encode.h"
#include "ft8/message.h"
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace nesdr {
namespace {

constexpr int kSampleRate = 12000;
constexpr int kTimeOsr = 2;
constexpr int kFreqOsr = 2;
constexpr int kMinScore = 10;
constexpr int kMaxCandidates = 140;
constexpr int kLdpcIterations = 25;
constexpr int kMaxDecoded = 50;

void gfskPulse(int nSpsym, float symbolBt, float* pulse) {
    constexpr float kGfsk = 5.336446f;
    for (int i = 0; i < 3 * nSpsym; ++i) {
        const float t = i / static_cast<float>(nSpsym) - 1.5f;
        const float arg1 = kGfsk * symbolBt * (t + 0.5f);
        const float arg2 = kGfsk * symbolBt * (t - 0.5f);
        pulse[i] = (std::erf(arg1) - std::erf(arg2)) / 2.0f;
    }
}

void synthGfsk(const uint8_t* symbols, int nSym, float f0, float symbolBt, float symbolPeriod, int signalRate,
               float* signal) {
    const int nSpsym = static_cast<int>(0.5f + signalRate * symbolPeriod);
    const int nWave = nSym * nSpsym;
    const float dphiPeak = 2.0f * static_cast<float>(M_PI) / static_cast<float>(nSpsym);
    std::vector<float> dphi(static_cast<size_t>(nWave + 2 * nSpsym), 2.0f * static_cast<float>(M_PI) * f0 / signalRate);
    std::vector<float> pulse(static_cast<size_t>(3 * nSpsym));
    gfskPulse(nSpsym, symbolBt, pulse.data());
    for (int i = 0; i < nSym; ++i) {
        const int ib = i * nSpsym;
        for (int j = 0; j < 3 * nSpsym; ++j) {
            dphi[static_cast<size_t>(j + ib)] += dphiPeak * symbols[i] * pulse[static_cast<size_t>(j)];
        }
    }
    for (int j = 0; j < 2 * nSpsym; ++j) {
        dphi[static_cast<size_t>(j)] += dphiPeak * pulse[static_cast<size_t>(j + nSpsym)] * symbols[0];
        dphi[static_cast<size_t>(j + nSym * nSpsym)] += dphiPeak * pulse[static_cast<size_t>(j)] * symbols[nSym - 1];
    }
    float phi = 0.0f;
    for (int k = 0; k < nWave; ++k) {
        signal[k] = std::sin(phi);
        phi = std::fmod(phi + dphi[static_cast<size_t>(k + nSpsym)], 2.0f * static_cast<float>(M_PI));
    }
    const int nRamp = nSpsym / 8;
    for (int i = 0; i < nRamp; ++i) {
        const float env = (1.0f - std::cos(2.0f * static_cast<float>(M_PI) * i / (2.0f * nRamp))) / 2.0f;
        signal[i] *= env;
        signal[nWave - 1 - i] *= env;
    }
}

std::vector<Ft8Spot> decodeMonitor(const monitor_t& mon) {
    std::vector<Ft8Spot> out;
    const ftx_waterfall_t* wf = &mon.wf;
    ftx_candidate_t candidates[kMaxCandidates];
    const int nCand = ftx_find_candidates(wf, kMaxCandidates, candidates, kMinScore);
    ftx_message_t decoded[kMaxDecoded];
    ftx_message_t* table[kMaxDecoded];
    for (int i = 0; i < kMaxDecoded; ++i) table[i] = nullptr;
    int nDecoded = 0;
    for (int idx = 0; idx < nCand; ++idx) {
        const ftx_candidate_t* cand = &candidates[idx];
        ftx_message_t message;
        ftx_decode_status_t status;
        if (!ftx_decode_candidate(wf, cand, kLdpcIterations, &message, &status)) continue;
        int slot = message.hash % kMaxDecoded;
        bool empty = false;
        bool duplicate = false;
        do {
            if (table[slot] == nullptr) empty = true;
            else if (table[slot]->hash == message.hash &&
                     std::memcmp(table[slot]->payload, message.payload, sizeof(message.payload)) == 0) {
                duplicate = true;
            } else {
                slot = (slot + 1) % kMaxDecoded;
            }
        } while (!empty && !duplicate);
        if (!empty) continue;
        std::memcpy(&decoded[slot], &message, sizeof(message));
        table[slot] = &decoded[slot];
        ++nDecoded;
        char text[FTX_MAX_MESSAGE_LENGTH];
        ftx_message_offsets_t offsets;
        if (ftx_message_decode(&message, nullptr, text, &offsets) != FTX_MESSAGE_RC_OK) continue;
        Ft8Spot spot;
        spot.text = text;
        spot.freqHz = (mon.min_bin + cand->freq_offset + static_cast<float>(cand->freq_sub) / wf->freq_osr) /
                      mon.symbol_period;
        spot.dtSec = (cand->time_offset + static_cast<float>(cand->time_sub) / wf->time_osr) * mon.symbol_period;
        spot.snrDb = cand->score * 0.5f;
        out.push_back(std::move(spot));
        if (nDecoded >= kMaxDecoded) break;
    }
    return out;
}

}  // namespace

struct Ft8Decoder::Impl {
    monitor_t mon{};
    std::vector<float> pending;
};

Ft8Decoder::Ft8Decoder() : impl_(new Impl) {}

Ft8Decoder::~Ft8Decoder() {
    if (monitorReady_) monitor_free(&impl_->mon);
    delete impl_;
}

void Ft8Decoder::ensureMonitor() {
    if (monitorReady_) return;
    monitor_config_t cfg{};
    cfg.f_min = 200.0f;
    cfg.f_max = 3000.0f;
    cfg.sample_rate = kSampleRate;
    cfg.time_osr = kTimeOsr;
    cfg.freq_osr = kFreqOsr;
    cfg.protocol = FTX_PROTOCOL_FT8;
    monitor_init(&impl_->mon, &cfg);
    monitorReady_ = true;
}

void Ft8Decoder::reset() {
    resampled_.clear();
    impl_->pending.clear();
    resamplePhase_ = 0.0;
    slotIndex_ = -1;
    spots_.clear();
    if (monitorReady_) monitor_reset(&impl_->mon);
}

int Ft8Decoder::utcSlotIndex() const {
    const std::time_t now = std::time(nullptr);
    return static_cast<int>(now / 15);
}

void Ft8Decoder::processAvailable() {
    ensureMonitor();
    const int block = impl_->mon.block_size;
    while (static_cast<int>(impl_->pending.size()) >= block) {
        monitor_process(&impl_->mon, impl_->pending.data());
        impl_->pending.erase(impl_->pending.begin(), impl_->pending.begin() + block);
    }
}

void Ft8Decoder::finishSlot() {
    if (!monitorReady_ || impl_->mon.wf.num_blocks < 50) {
        if (monitorReady_) monitor_reset(&impl_->mon);
        impl_->pending.clear();
        return;
    }
    auto decoded = decodeMonitor(impl_->mon);
    for (auto& spot : decoded) spots_.push_back(std::move(spot));
    if (spots_.size() > 200) spots_.erase(spots_.begin(), spots_.begin() + static_cast<long>(spots_.size() - 200));
    monitor_reset(&impl_->mon);
    impl_->pending.clear();
}

void Ft8Decoder::pushAudio(const float* samples, size_t n, double sampleRate) {
    if (!samples || n == 0 || sampleRate <= 0.0) return;
    const int slot = utcSlotIndex();
    if (slotIndex_ < 0) slotIndex_ = slot;
    if (slot != slotIndex_) {
        finishSlot();
        slotIndex_ = slot;
    }

    // Resample incoming audio to 12 kHz with a simple linear interpolator.
    const double step = sampleRate / static_cast<double>(kSampleRate);
    for (size_t i = 0; i < n; ++i) {
        resampled_.push_back(samples[i]);
    }
    while (resamplePhase_ + 1.0 < static_cast<double>(resampled_.size())) {
        const size_t i0 = static_cast<size_t>(resamplePhase_);
        const float frac = static_cast<float>(resamplePhase_ - static_cast<double>(i0));
        const float s = resampled_[i0] * (1.0f - frac) + resampled_[i0 + 1] * frac;
        impl_->pending.push_back(s);
        resamplePhase_ += step;
    }
    const size_t drop = static_cast<size_t>(resamplePhase_);
    if (drop > 0 && drop <= resampled_.size()) {
        resampled_.erase(resampled_.begin(), resampled_.begin() + static_cast<long>(drop));
        resamplePhase_ -= static_cast<double>(drop);
    }
    processAvailable();
}

std::string Ft8Decoder::lastText() const {
    return spots_.empty() ? std::string() : spots_.back().text;
}

std::vector<Ft8Spot> Ft8Decoder::decodeSlot(const float* samples12k, size_t n) {
    monitor_t mon{};
    monitor_config_t cfg{};
    cfg.f_min = 200.0f;
    cfg.f_max = 3000.0f;
    cfg.sample_rate = kSampleRate;
    cfg.time_osr = kTimeOsr;
    cfg.freq_osr = kFreqOsr;
    cfg.protocol = FTX_PROTOCOL_FT8;
    monitor_init(&mon, &cfg);
    const int block = mon.block_size;
    for (size_t pos = 0; pos + static_cast<size_t>(block) <= n; pos += static_cast<size_t>(block)) {
        monitor_process(&mon, samples12k + pos);
    }
    auto spots = decodeMonitor(mon);
    monitor_free(&mon);
    return spots;
}

std::vector<float> Ft8Decoder::synthesizeSlot(const std::string& message, float toneHz) {
    ftx_message_t msg;
    ftx_message_init(&msg);
    if (ftx_message_encode(&msg, nullptr, message.c_str()) != FTX_MESSAGE_RC_OK) return {};
    uint8_t tones[FT8_NN];
    ft8_encode(msg.payload, tones);
    const int nSamples = static_cast<int>(0.5f + FT8_NN * FT8_SYMBOL_PERIOD * kSampleRate);
    const int nSilence = (static_cast<int>(FT8_SLOT_TIME * kSampleRate) - nSamples) / 2;
    std::vector<float> slot(static_cast<size_t>(FT8_SLOT_TIME * kSampleRate), 0.0f);
    synthGfsk(tones, FT8_NN, toneHz, 2.0f, FT8_SYMBOL_PERIOD, kSampleRate, slot.data() + nSilence);
    return slot;
}

}  // namespace nesdr
