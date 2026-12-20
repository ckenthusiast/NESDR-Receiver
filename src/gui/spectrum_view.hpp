#pragma once

#include "dsp/spectrum.hpp"
#include "util/types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace nesdr {

enum class WaterfallPalette {
    Classic,
    Viridis,
    Plasma,
    Grayscale
};

struct SpectrumViewState {
    float dbMin = -120.0f;
    float dbMax = 0.0f;
    bool peakHold = true;
    WaterfallPalette palette = WaterfallPalette::Classic;
    float zoom = 1.0f;
    float pan = 0.0f;  // -0.5 .. 0.5 of full span
};

struct SpectrumFlag {
    double frequencyHz = 0.0;
    std::string label;
    int index = -1;
};

struct SpectrumInteraction {
    bool tuned = false;
    bool panned = false;
    double tunedHz = 0.0;
    float wheelSteps = 0.0f;
    bool flagClicked = false;
    int flagIndex = -1;
    bool bandwidthChanged = false;
    float bandwidthHz = 0.0f;
};

class SpectrumView {
public:
    SpectrumView();
    ~SpectrumView();

    void setPalette(WaterfallPalette p);
    SpectrumInteraction draw(const SpectrumFrame& frame, double vfoHz, float bandwidthHz, DemodMode mode,
                             SpectrumViewState& state, float height, const std::vector<SpectrumFlag>& flags = {},
                             const std::vector<SpectrumFlag>& dbLabels = {});

private:
    void ensureTexture(int width);
    void pushWaterfallRow(const SpectrumFrame& frame, const SpectrumViewState& state);
    void colorize(float t, WaterfallPalette p, uint8_t& r, uint8_t& g, uint8_t& b) const;
    float visibleStart(const SpectrumViewState& state) const;
    float visibleEnd(const SpectrumViewState& state) const;
    double xToHz(float x, float x0, float x1, const SpectrumFrame& frame, const SpectrumViewState& state) const;
    float hzToX(double hz, float x0, float x1, const SpectrumFrame& frame, const SpectrumViewState& state) const;

    unsigned int tex_ = 0;
    int texW_ = 0;
    int texH_ = 512;
    int writeRow_ = 0;
    uint64_t lastGeneration_ = 0;
    std::vector<uint8_t> pixels_;
    WaterfallPalette palette_ = WaterfallPalette::Classic;
};

}  // namespace nesdr
