#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace nesdr {

struct Ft8Spot {
    std::string text;
    float freqHz = 0.0f;
    float dtSec = 0.0f;
    float snrDb = 0.0f;
};

// Receive-only FT8 decoder. Feed demodulated audio; completed 15-second UTC
// slots produce message spots. No transmit path is provided.
class Ft8Decoder {
public:
    Ft8Decoder();
    ~Ft8Decoder();

    Ft8Decoder(const Ft8Decoder&) = delete;
    Ft8Decoder& operator=(const Ft8Decoder&) = delete;

    void reset();
    void pushAudio(const float* samples, size_t n, double sampleRate);
    const std::vector<Ft8Spot>& spots() const { return spots_; }
    std::string lastText() const;

    // Offline helper used by tests: decode one 12 kHz slot of audio.
    static std::vector<Ft8Spot> decodeSlot(const float* samples12k, size_t n);

    // Test helper: synthesise a 12 kHz FT8 slot for a standard message.
    static std::vector<float> synthesizeSlot(const std::string& message, float toneHz = 1000.0f);

private:
    void ensureMonitor();
    void processAvailable();
    void finishSlot();
    int utcSlotIndex() const;

    struct Impl;
    Impl* impl_ = nullptr;
    std::vector<float> resampled_;
    double resamplePhase_ = 0.0;
    int slotIndex_ = -1;
    bool monitorReady_ = false;
    std::vector<Ft8Spot> spots_;
};

}  // namespace nesdr
