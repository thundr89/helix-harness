#pragma once

#include <algorithm>
#include <cfloat>
#include <string>
#include <vector>

#include <imgui_internal.h>

struct ChatSelection {
    void beginFrame() {
        text.clear();
        runs.clear();
    }

    void separator(const char *value) {
        if (!text.empty()) text += value;
    }

    void run(ImVec2 pos, ImFont *font, float size, const char *begin, const char *end,
             float width, float height) {
        if (begin == end) return;
        const size_t start = text.size();
        text.append(begin, end);
        runs.push_back({pos, font, size, width, height, start, text.size()});
    }

    // Follow ImGui's word-wrap positions while retaining the original bytes
    // between visual lines for the clipboard.
    void wrapped(ImVec2 pos, ImFont *font, float size, float width, const std::string &value) {
        if (value.empty()) return;
        const size_t start = text.size();
        text += value;
        const char *begin = value.data(), *end = begin + value.size();
        for (const char *line = begin; line < end; pos.y += size) {
            const char *stop = font->CalcWordWrapPositionA(size / font->FontSize, line, end, width);
            while (stop < end && (static_cast<unsigned char>(*stop) & 0xC0) == 0x80) ++stop;
            const char *newline = std::find(line, stop, '\n');
            const float length = font->CalcTextSizeA(size, FLT_MAX, 0, line, newline).x;
            runs.push_back({pos, font, size, length, size,
                            start + size_t(line - begin), start + size_t(newline - begin)});
            line = newline;
            if (newline == stop)
                while (line < end && ImCharIsBlankA(*line)) ++line;
            if (line < end && *line == '\n') ++line;
        }
    }

    bool hasSelection() const {
        return std::min(anchor, text.size()) != std::min(caret, text.size());
    }

    void selectAll() {
        anchor = 0;
        caret = text.size();
    }

    void copy() const {
        const size_t begin = std::min({anchor, caret, text.size()});
        const size_t end = std::min(std::max(anchor, caret), text.size());
        if (begin != end) ImGui::SetClipboardText(text.substr(begin, end - begin).c_str());
    }

    void mouse(bool hovered, bool popupOpen, ImU32 color) {
        auto *draw = ImGui::GetWindowDrawList();
        const auto clipMin = draw->GetClipRectMin();
        const auto clipMax = draw->GetClipRectMax();
        auto mouse = ImGui::GetMousePos();
        if (hovered && !popupOpen && ImGui::GetActiveID() == 0 &&
            mouse.x >= clipMin.x && mouse.x < clipMax.x && mouse.y >= clipMin.y && mouse.y < clipMax.y) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                caret = offsetAt(mouse);
                if (!ImGui::GetIO().KeyShift) anchor = caret;
                dragging = !runs.empty();
            }
        }
        if (dragging) {
            if (!popupOpen) {
                const float y = std::clamp(mouse.y, clipMin.y, clipMax.y);
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && y != mouse.y)
                    ImGui::SetScrollY(ImGui::GetScrollY() + std::clamp(mouse.y - y, -28.f, 28.f));
                mouse.y = y;
                caret = offsetAt(mouse);
            }
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || popupOpen) dragging = false;
        }
        const auto lo = std::min(anchor, caret), hi = std::max(anchor, caret);
        if (lo == hi) return;
        for (const auto &r : runs) {
            const size_t begin = std::max(lo, r.begin), end = std::min(hi, r.end);
            if (begin >= end || r.pos.y >= clipMax.y || r.pos.y + r.height <= clipMin.y) continue;
            const float x1 = xAt(r, begin), x2 = xAt(r, end);
            draw->AddRectFilled({x1, r.pos.y}, {x2, r.pos.y + r.height}, color);
        }
    }

private:
    std::string text;
    size_t anchor = 0, caret = 0;
    bool dragging = false;

    struct Run {
        ImVec2 pos;
        ImFont *font;
        float size, width, height;
        size_t begin, end;
    };
    std::vector<Run> runs;

    float xAt(const Run &r, size_t offset) const {
        if (offset == r.end) return r.pos.x + r.width;
        const char *start = text.data() + r.begin;
        return r.pos.x + r.font->CalcTextSizeA(r.size, FLT_MAX, 0, start, text.data() + offset).x;
    }

    size_t offsetAt(ImVec2 mouse) const {
        const Run *hit = nullptr;
        float bestY = FLT_MAX, bestX = FLT_MAX;
        for (const auto &r : runs) {
            const float dy = std::max({r.pos.y - mouse.y, mouse.y - r.pos.y - r.height, 0.f});
            const float dx = std::max({r.pos.x - mouse.x, mouse.x - r.pos.x - r.width, 0.f});
            if (dy < bestY || (dy == bestY && dx < bestX)) {
                hit = &r;
                bestY = dy;
                bestX = dx;
            }
        }
        if (!hit || mouse.y < runs.front().pos.y) return 0;
        if (mouse.y > runs.back().pos.y + runs.back().height) return text.size();
        if (mouse.x <= hit->pos.x) return hit->begin;
        if (mouse.x >= hit->pos.x + hit->width) return hit->end;
        const char *p = text.data() + hit->begin, *end = text.data() + hit->end;
        const float scale = hit->size / hit->font->FontSize;
        float x = hit->pos.x;
        while (p < end) {
            unsigned int codepoint;
            const int bytes = ImTextCharFromUtf8(&codepoint, p, end);
            if (bytes <= 0) break;
            const float advance = p + bytes == end ? hit->pos.x + hit->width - x
                : codepoint == '\r' ? 0.f : hit->font->GetCharAdvance(static_cast<ImWchar>(codepoint)) * scale;
            if (mouse.x < x + advance * .5f) break;
            x += advance;
            p += bytes;
        }
        return size_t(p - text.data());
    }
};
