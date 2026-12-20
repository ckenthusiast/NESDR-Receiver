#include "gui/theme.hpp"

#include "imgui.h"

namespace nesdr {

void applyDarkTheme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& s = ImGui::GetStyle();
    s.WindowRounding = 0.0f;
    s.ChildRounding = 6.0f;
    s.FrameRounding = 5.0f;
    s.GrabRounding = 4.0f;
    s.PopupRounding = 6.0f;
    s.ScrollbarRounding = 6.0f;
    s.TabRounding = 5.0f;
    s.WindowBorderSize = 0.0f;
    s.FrameBorderSize = 0.0f;
    s.ChildBorderSize = 1.0f;
    s.ItemSpacing = ImVec2(10, 8);
    s.ItemInnerSpacing = ImVec2(8, 6);
    s.WindowPadding = ImVec2(12, 10);
    s.FramePadding = ImVec2(10, 6);
    s.CellPadding = ImVec2(8, 5);
    s.ScrollbarSize = 12.0f;
    s.GrabMinSize = 12.0f;

    ImVec4* c = s.Colors;
    c[ImGuiCol_WindowBg] = ImVec4(0.075f, 0.086f, 0.106f, 1.00f);
    c[ImGuiCol_ChildBg] = ImVec4(0.098f, 0.114f, 0.141f, 1.00f);
    c[ImGuiCol_PopupBg] = ImVec4(0.10f, 0.12f, 0.15f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(0.22f, 0.27f, 0.34f, 0.80f);
    c[ImGuiCol_FrameBg] = ImVec4(0.14f, 0.16f, 0.20f, 1.00f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.18f, 0.22f, 0.28f, 1.00f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.22f, 0.28f, 0.36f, 1.00f);
    c[ImGuiCol_TitleBg] = ImVec4(0.08f, 0.10f, 0.13f, 1.00f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.11f, 0.15f, 0.20f, 1.00f);
    c[ImGuiCol_MenuBarBg] = ImVec4(0.09f, 0.11f, 0.14f, 1.00f);
    c[ImGuiCol_Header] = ImVec4(0.16f, 0.30f, 0.42f, 0.85f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.20f, 0.40f, 0.56f, 0.95f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.22f, 0.48f, 0.66f, 1.00f);
    c[ImGuiCol_Button] = ImVec4(0.16f, 0.34f, 0.48f, 1.00f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.44f, 0.62f, 1.00f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.18f, 0.52f, 0.72f, 1.00f);
    c[ImGuiCol_SliderGrab] = ImVec4(0.35f, 0.74f, 0.86f, 1.00f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.45f, 0.84f, 0.95f, 1.00f);
    c[ImGuiCol_CheckMark] = ImVec4(0.40f, 0.84f, 0.92f, 1.00f);
    c[ImGuiCol_Tab] = ImVec4(0.12f, 0.16f, 0.21f, 1.00f);
    c[ImGuiCol_TabHovered] = ImVec4(0.22f, 0.42f, 0.58f, 1.00f);
    c[ImGuiCol_TabActive] = ImVec4(0.18f, 0.36f, 0.52f, 1.00f);
    c[ImGuiCol_PlotLines] = ImVec4(0.40f, 0.85f, 0.70f, 1.00f);
    c[ImGuiCol_Text] = ImVec4(0.91f, 0.94f, 0.97f, 1.00f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.55f, 0.60f, 0.66f, 1.00f);
    c[ImGuiCol_Separator] = ImVec4(0.24f, 0.30f, 0.38f, 1.00f);
}

}  // namespace nesdr
