#pragma once

// Native Dear ImGui recreation of Basalt's browser monitor/console (without Chat).
// Included as a method helper inside View (ui/view.hpp).

inline void drawSparkline(ImDrawList *dl, float x, float y, float w, float h,
                          const std::deque<float> &vals, ImU32 lineCol, ImU32 fillCol, ImU32 baseCol) {
    dl->AddLine({x, y + h - 1}, {x + w, y + h - 1}, baseCol, 1.0f);
    if (vals.empty() || w < 8.f || h < 8.f)
        return;
    float mx = 10.f;
    for (float v : vals)
        if (v > mx) mx = v;
    const size_t n = vals.size();
    const float dx = n > 1 ? w / float(n - 1) : 0.f;
    for (size_t i = 0; i < n; ++i) {
        const float px = n > 1 ? x + float(i) * dx : x + w * 0.5f;
        const float py = y + h - 2.f - std::clamp(vals[i] / mx, 0.f, 1.f) * (h - 6.f);
        if (i + 1 < n) {
            const float nx = x + float(i + 1) * dx;
            const float ny = y + h - 2.f - std::clamp(vals[i + 1] / mx, 0.f, 1.f) * (h - 6.f);
            dl->AddQuadFilled({px, py}, {nx, ny}, {nx, y + h - 1}, {px, y + h - 1}, fillCol);
            dl->AddLine({px, py}, {nx, ny}, lineCol, 1.7f);
        } else if (n == 1) {
            dl->AddCircleFilled({px, py}, 2.5f, lineCol);
        }
    }
}

inline void drawWeightMap(ImDrawList *dl, float x, float y, float w, float h,
                          const std::vector<uint8_t> &homes,
                          ImU32 vramCol, ImU32 peerCol, ImU32 ramCol, ImU32 fileCol, ImU32 emptyCol) {
    const int cols = 48;
    const int rows = 12;  // 48 * 12 = 576 cells (matches Basalt kExpertMapCells)
    const float gap = 1.5f;
    const float cw = std::max(2.f, (w - gap * (cols - 1)) / cols);
    const float ch = std::max(2.f, (h - gap * (rows - 1)) / rows);
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            const size_t idx = size_t(r * cols + c);
            ImU32 col = emptyCol;
            if (idx < homes.size()) {
                switch (homes[idx]) {
                    case 0: col = vramCol; break;
                    case 1: col = peerCol; break;
                    case 2: col = ramCol; break;
                    case 3: col = fileCol; break;
                    default: col = emptyCol; break;
                }
            }
            const float cx = x + c * (cw + gap);
            const float cy = y + r * (ch + gap);
            dl->AddRectFilled({cx, cy}, {cx + cw, cy + ch}, col, 1.0f);
        }
    }
}

inline std::string fmtBytesGib(int64_t bytes) {
    if (bytes <= 0) return "-";
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.2f GiB", double(bytes) / (1024.0 * 1024.0 * 1024.0));
    return buf;
}

inline std::string fmtTokK(int64_t n) {
    if (n >= 1000000) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1fM", double(n) / 1000000.0);
        return buf;
    }
    if (n >= 1000) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1fk", double(n) / 1000.0);
        return buf;
    }
    return std::to_string(n);
}
