#pragma once

#include <imgui.h>

struct MenuStyle {
    static constexpr int baseFontSize = 13;
    static constexpr int fontStep = 3;
    static constexpr int fontCount = 4;

    static int fontIndex(int monitorHeight) {
        if (monitorHeight >= 2000) return 3;
        if (monitorHeight >= 1600) return 2;
        if (monitorHeight >= 1300) return 1;
        return 0;
    }

    explicit MenuStyle(ImFont *font) {
        const float scale = font->FontSize / baseFontSize;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {9.f * scale, 7.f * scale});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {9.f * scale, 5.f * scale});
        ImGui::PushFont(font);
    }

    ~MenuStyle() {
        ImGui::PopFont();
        ImGui::PopStyleVar(2);
    }

    MenuStyle(const MenuStyle &) = delete;
    MenuStyle &operator=(const MenuStyle &) = delete;
};
