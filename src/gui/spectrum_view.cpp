#include "gui/spectrum_view.hpp"

#include "imgui.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <GL/gl.h>
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace nesdr {

SpectrumView::SpectrumView() = default;

SpectrumView::~SpectrumView() {
    if (tex_) {
        glDeleteTextures(1, &tex_);
        tex_ = 0;
    }
}

void SpectrumView::setPalette(WaterfallPalette p) {
    palette_ = p;
}

void SpectrumView::ensureTexture(int width) {
    width = std::max(64, width);
    if (tex_ && width == texW_) {
        return;
    }
    texW_ = width;
    pixels_.assign(static_cast<size_t>(texW_ * texH_ * 4), 0);
    if (!tex_) {
        glGenTextures(1, &tex_);
    }
    glBindTexture(GL_TEXTURE_2D, tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, texW_, texH_, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
}

void SpectrumView::colorize(float t, WaterfallPalette p, uint8_t& r, uint8_t& g, uint8_t& b) const {
    t = std::clamp(t, 0.0f, 1.0f);
    auto lerp = [](float a, float b, float u) { return a + (b - a) * u; };
    float rf = 0, gf = 0, bf = 0;
    switch (p) {
        case WaterfallPalette::Grayscale:
            rf = gf = bf = t;
            break;
        case WaterfallPalette::Viridis: {
            const float r0 = 0.267f, g0 = 0.005f, b0 = 0.329f;
            const float r1 = 0.128f, g1 = 0.567f, b1 = 0.551f;
            const float r2 = 0.993f, g2 = 0.906f, b2 = 0.144f;
            if (t < 0.5f) {
                const float u = t * 2.0f;
                rf = lerp(r0, r1, u);
                gf = lerp(g0, g1, u);
                bf = lerp(b0, b1, u);
            } else {
                const float u = (t - 0.5f) * 2.0f;
                rf = lerp(r1, r2, u);
                gf = lerp(g1, g2, u);
                bf = lerp(b1, b2, u);
            }
            break;
        }
        case WaterfallPalette::Plasma: {
            rf = std::clamp(1.4f * t, 0.0f, 1.0f);
            gf = std::clamp(1.6f * t - 0.4f, 0.0f, 1.0f);
            bf = std::clamp(0.6f + 0.4f * std::sin(t * 3.14f) - t, 0.0f, 1.0f);
            break;
        }
        case WaterfallPalette::Classic:
        default:
            if (t < 0.25f) {
                rf = 0;
                gf = 0;
                bf = t / 0.25f;
            } else if (t < 0.5f) {
                rf = 0;
                gf = (t - 0.25f) / 0.25f;
                bf = 1.0f;
            } else if (t < 0.75f) {
                rf = (t - 0.5f) / 0.25f;
                gf = 1.0f;
                bf = 1.0f - rf;
            } else {
                rf = 1.0f;
                gf = 1.0f - (t - 0.75f) / 0.25f;
                bf = 0;
            }
            break;
    }
    r = static_cast<uint8_t>(rf * 255.0f);
    g = static_cast<uint8_t>(gf * 255.0f);
    b = static_cast<uint8_t>(bf * 255.0f);
}

float SpectrumView::visibleStart(const SpectrumViewState& state) const {
    const float half = 0.5f / std::max(1.0f, state.zoom);
    return std::clamp(0.5f + state.pan - half, 0.0f, 1.0f);
}

float SpectrumView::visibleEnd(const SpectrumViewState& state) const {
    const float half = 0.5f / std::max(1.0f, state.zoom);
    return std::clamp(0.5f + state.pan + half, 0.0f, 1.0f);
}

double SpectrumView::xToHz(float x, float x0, float x1, const SpectrumFrame& frame,
                           const SpectrumViewState& state) const {
    const float u = (x1 > x0) ? (x - x0) / (x1 - x0) : 0.0f;
    const float a = visibleStart(state);
    const float b = visibleEnd(state);
    const float f = a + std::clamp(u, 0.0f, 1.0f) * (b - a);
    return frame.centerHz + (static_cast<double>(f) - 0.5) * frame.sampleRate;
}

float SpectrumView::hzToX(double hz, float x0, float x1, const SpectrumFrame& frame,
                          const SpectrumViewState& state) const {
    const float f = static_cast<float>((hz - frame.centerHz) / frame.sampleRate + 0.5);
    const float a = visibleStart(state);
    const float b = visibleEnd(state);
    const float u = (b > a) ? (f - a) / (b - a) : 0.0f;
    return x0 + u * (x1 - x0);
}

void SpectrumView::pushWaterfallRow(const SpectrumFrame& frame, const SpectrumViewState& state) {
    if (frame.db.empty() || texW_ <= 0) {
        return;
    }
    // Scroll down by one row.
    const int stride = texW_ * 4;
    std::move(pixels_.begin(), pixels_.end() - stride, pixels_.begin() + stride);

    const float a = visibleStart(state);
    const float b = visibleEnd(state);
    for (int x = 0; x < texW_; ++x) {
        const float u = a + (static_cast<float>(x) + 0.5f) / static_cast<float>(texW_) * (b - a);
        const int bin = std::clamp(static_cast<int>(u * static_cast<float>(frame.db.size() - 1)), 0,
                                   static_cast<int>(frame.db.size() - 1));
        const float db = frame.db[static_cast<size_t>(bin)];
        const float t = (db - state.dbMin) / std::max(1.0f, state.dbMax - state.dbMin);
        uint8_t r, g, bcol;
        colorize(t, state.palette, r, g, bcol);
        const size_t i = static_cast<size_t>(x * 4);
        pixels_[i] = r;
        pixels_[i + 1] = g;
        pixels_[i + 2] = bcol;
        pixels_[i + 3] = 255;
    }
    glBindTexture(GL_TEXTURE_2D, tex_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, texW_, texH_, GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
}

SpectrumInteraction SpectrumView::draw(const SpectrumFrame& frame, double vfoHz, float bandwidthHz,
                                       DemodMode mode, SpectrumViewState& state, float height,
                                       const std::vector<SpectrumFlag>& flags,
                                       const std::vector<SpectrumFlag>& dbLabels) {
    SpectrumInteraction hit;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float width = std::max(64.0f, avail.x);
    const float specH = height * 0.42f;
    const float wfH = height - specH - 8.0f;

    ensureTexture(static_cast<int>(width));
    if (!frame.db.empty() && frame.generation != lastGeneration_) {
        pushWaterfallRow(frame, state);
        lastGeneration_ = frame.generation;
    }

    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("spectrum_canvas", ImVec2(width, specH));
    const bool specHover = ImGui::IsItemHovered();
    const ImVec2 p1(p0.x + width, p0.y + specH);
    const float axisL = 46.0f;
    const float axisB = 18.0f;
    const float flagH = 18.0f;
    const float plotX0 = p0.x + axisL;
    const float plotX1 = p1.x - 6.0f;
    const float plotY0 = p0.y + flagH;
    const float plotY1 = p1.y - axisB;
    const float plotW = std::max(8.0f, plotX1 - plotX0);
    const float plotH = std::max(8.0f, plotY1 - plotY0);

    dl->AddRectFilled(p0, p1, IM_COL32(8, 10, 14, 255));
    dl->AddRect(p0, p1, IM_COL32(40, 50, 64, 255));

    const int dbTicks = plotH < 100.0f ? 2 : 5;
    for (int i = 0; i <= dbTicks; ++i) {
        const float db = state.dbMax - (state.dbMax - state.dbMin) * static_cast<float>(i) / static_cast<float>(dbTicks);
        const float y = plotY0 + plotH * static_cast<float>(i) / static_cast<float>(dbTicks);
        dl->AddLine(ImVec2(plotX0, y), ImVec2(plotX1, y), IM_COL32(30, 36, 46, 255));
        char lab[16];
        std::snprintf(lab, sizeof(lab), "%.0f", db);
        dl->AddText(ImVec2(p0.x + 4.0f, y - 7.0f), IM_COL32(150, 164, 180, 255), lab);
    }
    dl->AddText(ImVec2(p0.x + 4.0f, p0.y + 2.0f), IM_COL32(120, 136, 154, 255), "dBFS");

    const double vis0 = xToHz(plotX0, plotX0, plotX1, frame, state);
    const double vis1 = xToHz(plotX1, plotX0, plotX1, frame, state);
    const double span = std::max(1.0, vis1 - vis0);
    double tick = 100e3;
    if (span > 8e6) tick = 1e6;
    else if (span > 3e6) tick = 500e3;
    else if (span > 1.2e6) tick = 200e3;
    else if (span < 200e3) tick = 10e3;
    const double first = std::ceil(vis0 / tick) * tick;
    float lastLabelX = -1000.0f;
    for (double f = first; f <= vis1 + 1.0; f += tick) {
        const float x = hzToX(f, plotX0, plotX1, frame, state);
        if (x < plotX0 - 1.0f || x > plotX1 + 1.0f) continue;
        dl->AddLine(ImVec2(x, plotY0), ImVec2(x, plotY1), IM_COL32(30, 36, 46, 255));
        if (x - lastLabelX < 62.0f) continue;
        char lab[24];
        if (tick >= 1e6) std::snprintf(lab, sizeof(lab), "%.1f", f / 1e6);
        else std::snprintf(lab, sizeof(lab), "%.3f", f / 1e6);
        dl->AddText(ImVec2(x - 18.0f, plotY1 + 2.0f), IM_COL32(170, 184, 200, 255), lab);
        lastLabelX = x;
    }

    auto dbToY = [&](float db) {
        const float t = (db - state.dbMin) / std::max(1.0f, state.dbMax - state.dbMin);
        return plotY1 - std::clamp(t, 0.0f, 1.0f) * plotH;
    };

    dl->PushClipRect(ImVec2(plotX0, plotY0), ImVec2(plotX1, plotY1), true);
    if (frame.db.size() > 1) {
        const float a = visibleStart(state);
        const float b = visibleEnd(state);
        const int n = static_cast<int>(frame.db.size());
        ImVec2 prev;
        bool have = false;
        for (int x = 0; x < static_cast<int>(plotW); ++x) {
            const float u = a + (static_cast<float>(x) + 0.5f) / plotW * (b - a);
            const int bin = std::clamp(static_cast<int>(u * (n - 1)), 0, n - 1);
            const ImVec2 pt(plotX0 + static_cast<float>(x), dbToY(frame.db[static_cast<size_t>(bin)]));
            if (have) {
                dl->AddLine(prev, pt, IM_COL32(80, 220, 170, 255), 1.4f);
            }
            prev = pt;
            have = true;
        }
        if (state.peakHold && frame.peak.size() == frame.db.size()) {
            have = false;
            for (int x = 0; x < static_cast<int>(plotW); ++x) {
                const float u = a + (static_cast<float>(x) + 0.5f) / plotW * (b - a);
                const int bin = std::clamp(static_cast<int>(u * (n - 1)), 0, n - 1);
                const ImVec2 pt(plotX0 + static_cast<float>(x), dbToY(frame.peak[static_cast<size_t>(bin)]));
                if (have) {
                    dl->AddLine(prev, pt, IM_COL32(240, 180, 70, 140), 1.0f);
                }
                prev = pt;
                have = true;
            }
        }
    }
    dl->PopClipRect();

    // Passband overlay
    float bw = bandwidthHz;
    float lo = static_cast<float>(vfoHz) - bw * 0.5f;
    float hi = static_cast<float>(vfoHz) + bw * 0.5f;
    if (mode == DemodMode::USB || mode == DemodMode::CW) {
        lo = static_cast<float>(vfoHz);
        hi = static_cast<float>(vfoHz) + bw;
    } else if (mode == DemodMode::LSB) {
        lo = static_cast<float>(vfoHz) - bw;
        hi = static_cast<float>(vfoHz);
    }
    const float xLo = hzToX(lo, plotX0, plotX1, frame, state);
    const float xHi = hzToX(hi, plotX0, plotX1, frame, state);
    dl->AddRectFilled(ImVec2(xLo, plotY0), ImVec2(xHi, plotY1), IM_COL32(40, 140, 200, 40));
    dl->AddLine(ImVec2(xLo, plotY0), ImVec2(xLo, plotY1), IM_COL32(90, 180, 230, 200), 2.0f);
    dl->AddLine(ImVec2(xHi, plotY0), ImVec2(xHi, plotY1), IM_COL32(90, 180, 230, 200), 2.0f);
    const float xVfo = hzToX(vfoHz, plotX0, plotX1, frame, state);
    dl->AddLine(ImVec2(xVfo, plotY0), ImVec2(xVfo, plotY1), IM_COL32(255, 90, 90, 220), 1.5f);

    for (const auto& flag : flags) {
        const float x = hzToX(flag.frequencyHz, plotX0, plotX1, frame, state);
        if (x < plotX0 || x > plotX1) continue;
        dl->AddTriangleFilled(ImVec2(x, p0.y + 3.0f), ImVec2(x - 5.0f, p0.y + 12.0f), ImVec2(x + 5.0f, p0.y + 12.0f),
                              IM_COL32(240, 190, 70, 255));
        const ImVec2 ts = ImGui::CalcTextSize(flag.label.c_str());
        float tx = x + 6.0f;
        if (tx + ts.x > plotX1) tx = x - 6.0f - ts.x;
        dl->AddText(ImVec2(tx, p0.y + 1.0f), IM_COL32(240, 220, 150, 255), flag.label.c_str());
    }

    float lastDbX = -1000.0f;
    for (const auto& lab : dbLabels) {
        const float x = hzToX(lab.frequencyHz, plotX0, plotX1, frame, state);
        if (x < plotX0 || x > plotX1) continue;
        const ImVec2 ts = ImGui::CalcTextSize(lab.label.c_str());
        float tx = x - ts.x * 0.5f;
        if (tx < plotX0) tx = plotX0;
        if (tx + ts.x > plotX1) tx = plotX1 - ts.x;
        if (tx < lastDbX + 6.0f) continue;
        dl->AddLine(ImVec2(x, plotY1 - 10.0f), ImVec2(x, plotY1), IM_COL32(120, 190, 210, 140), 1.0f);
        dl->AddText(ImVec2(tx, plotY1 - 24.0f), IM_COL32(150, 206, 220, 210), lab.label.c_str());
        lastDbX = tx + ts.x;
    }

    static int dragEdge = 0;  // -1 left, +1 right
    if (specHover) {
        const float mx = ImGui::GetIO().MousePos.x;
        const double hz = xToHz(mx, plotX0, plotX1, frame, state);
        dl->AddLine(ImVec2(mx, plotY0), ImVec2(mx, plotY1), IM_COL32(220, 230, 240, 120));
        if (dragEdge == 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            ImGui::BeginTooltip();
            ImGui::Text("%.4f MHz  (click to tune)", hz / 1e6);
            ImGui::EndTooltip();
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            dragEdge = 0;
            if (std::fabs(mx - xLo) <= 6.0f) dragEdge = -1;
            else if (std::fabs(mx - xHi) <= 6.0f) dragEdge = 1;
            if (dragEdge == 0) {
                for (const auto& flag : flags) {
                    const float fx = hzToX(flag.frequencyHz, plotX0, plotX1, frame, state);
                    if (std::fabs(mx - fx) <= 8.0f && ImGui::GetIO().MousePos.y <= p0.y + flagH + 2.0f) {
                        hit.flagClicked = true;
                        hit.flagIndex = flag.index;
                        break;
                    }
                }
            }
        }
        if (dragEdge != 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            float newBw = bandwidthHz;
            if (mode == DemodMode::USB || mode == DemodMode::CW) {
                newBw = static_cast<float>(std::max(100.0, hz - vfoHz));
            } else if (mode == DemodMode::LSB) {
                newBw = static_cast<float>(std::max(100.0, vfoHz - hz));
            } else {
                newBw = static_cast<float>(std::max(200.0, std::fabs(hz - vfoHz) * 2.0));
            }
            hit.bandwidthChanged = true;
            hit.bandwidthHz = newBw;
        } else if (dragEdge == 0 && !hit.flagClicked &&
                   (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                    (ImGui::IsMouseDown(ImGuiMouseButton_Left) && ImGui::GetIO().MouseDelta.x != 0.0f))) {
            hit.tuned = true;
            hit.tunedHz = hz;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragEdge = 0;
        if (ImGui::GetIO().MouseWheel != 0.0f) {
            if (ImGui::GetIO().KeyCtrl) {
                state.zoom = std::clamp(state.zoom * (ImGui::GetIO().MouseWheel > 0 ? 1.15f : 0.87f), 1.0f, 32.0f);
            } else {
                hit.wheelSteps = ImGui::GetIO().MouseWheel;
            }
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
            // Pan the receiver centre, not only the view.
            const double hzPerPx = (frame.sampleRate / std::max(1.0f, state.zoom)) / std::max(1.0f, plotW);
            hit.panned = true;
            hit.tunedHz = frame.centerHz - static_cast<double>(ImGui::GetIO().MouseDelta.x) * hzPerPx;
        }
    }

    ImGui::Dummy(ImVec2(0, 4));
    const ImVec2 w0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("waterfall_canvas", ImVec2(width, wfH));
    const bool wfHover = ImGui::IsItemHovered();
    const ImVec2 w1(w0.x + width, w0.y + wfH);
    if (tex_) {
        dl->AddImage(static_cast<ImTextureID>(static_cast<intptr_t>(tex_)), w0, w1);
    }
    dl->AddRect(w0, w1, IM_COL32(40, 50, 64, 255));
    const float xVfoW = hzToX(vfoHz, plotX0, plotX1, frame, state);
    dl->AddLine(ImVec2(xVfoW, w0.y), ImVec2(xVfoW, w1.y), IM_COL32(255, 90, 90, 180), 1.2f);

    if (wfHover) {
        const float mx = ImGui::GetIO().MousePos.x;
        const double hz = xToHz(mx, plotX0, plotX1, frame, state);
        dl->AddLine(ImVec2(mx, w0.y), ImVec2(mx, w1.y), IM_COL32(220, 230, 240, 120));
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            ImGui::BeginTooltip();
            ImGui::Text("%.4f MHz  (click to tune)", hz / 1e6);
            ImGui::EndTooltip();
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
            (ImGui::IsMouseDown(ImGuiMouseButton_Left) && ImGui::GetIO().MouseDelta.x != 0.0f)) {
            hit.tuned = true;
            hit.tunedHz = hz;
        }
        if (ImGui::GetIO().MouseWheel != 0.0f && !ImGui::GetIO().KeyCtrl) {
            hit.wheelSteps = ImGui::GetIO().MouseWheel;
        }
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Right)) {
            state.pan -= ImGui::GetIO().MouseDelta.x / width / std::max(1.0f, state.zoom);
            state.pan = std::clamp(state.pan, -0.5f, 0.5f);
        }
    }
    return hit;
}

}  // namespace nesdr
