#include <windows.h>
#include "view.hpp"
#include <wincodec.h>
#include <wrl/client.h>
#include <cmath>
#include <map>

namespace {
using Microsoft::WRL::ComPtr;
bool validUtf8(const string &s) {
    return s.find('\0') == s.npos &&
           (s.empty() ||
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0) > 0);
}
// Decoded textures outlive Artifact::clear() so chat re-parses during
// streaming reuse the GPU upload instead of decoding every frame.
struct PicCache {
    struct Entry {
        uintmax_t size = 0;
        fs::file_time_type mtime{};
        std::shared_ptr<imgui_window::Texture> tex;
        unsigned width = 0, height = 0;
    };
    std::map<fs::path, Entry> entries;
    uint64_t pixels = 0;

    bool find(const fs::path &path, uintmax_t size, fs::file_time_type mtime, unsigned &w, unsigned &h,
              std::shared_ptr<imgui_window::Texture> &out) const {
        auto it = entries.find(path);
        if (it == entries.end() || it->second.size != size || it->second.mtime != mtime || !it->second.tex)
            return false;
        w = it->second.width;
        h = it->second.height;
        out = it->second.tex;
        return true;
    }
    void put(const fs::path &path, uintmax_t size, fs::file_time_type mtime,
             const std::shared_ptr<imgui_window::Texture> &tex, unsigned w, unsigned h) {
        const uint64_t px = uint64_t(w) * h;
        if (auto it = entries.find(path); it != entries.end() && it->second.tex)
        {
            pixels -= uint64_t(it->second.width) * it->second.height;
            entries.erase(it);
        }
        while (pixels + px > 16 * 1024 * 1024 && !entries.empty()) {
            pixels -= uint64_t(entries.begin()->second.width) * entries.begin()->second.height;
            entries.erase(entries.begin());
        }
        entries[path] = Entry{size, mtime, tex, w, h};
        pixels += px;
    }
};
PicCache pic_cache;

bool decode(Artifact::Picture &pic, const fs::path &path, size_t &budget, const string *data = nullptr) {
    uintmax_t size = 0;
    fs::file_time_type mtime{};
    bool stat_ok = false;
    if (!data && !path.empty()) {
        error_code ec;
        size = fs::file_size(path, ec);
        mtime = fs::last_write_time(path, ec);
        stat_ok = !ec;
        if (stat_ok) {
            unsigned w, h;
            std::shared_ptr<imgui_window::Texture> tex;
            if (pic_cache.find(path, size, mtime, w, h, tex)) {
                if (uint64_t(w) * h > budget) {
                    pic.error = "Image memory limit reached.";
                    return false;
                }
                budget -= size_t(w) * h;
                pic.width = w;
                pic.height = h;
                pic.texture = std::move(tex);
                return true;
            }
        }
    }
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> convert;
    GUID format{};
    ComPtr<IStream> memory;
    if (data) {
        memory.Attach(SHCreateMemStream(reinterpret_cast<const BYTE *>(data->data()), UINT(data->size())));
        if (!memory)
            return false;
    }
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        FAILED(memory ? factory->CreateDecoderFromStream(memory.Get(), nullptr,
                                                         WICDecodeMetadataCacheOnDemand, &decoder)
                      : factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                           WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetContainerFormat(&format)) ||
        !(format == GUID_ContainerFormatPng || format == GUID_ContainerFormatJpeg ||
          format == GUID_ContainerFormatBmp || format == GUID_ContainerFormatGif) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(frame->GetSize(&pic.width, &pic.height)) ||
        !pic.width || !pic.height)
        return false;
    if (pic.width > 16384 || pic.height > 16384 || uint64_t(pic.width) * pic.height > 64000000) {
        pic.error = "Image dimensions exceed the preview limit.";
        return false;
    }
    const double scale = min(1., (double)4096 / max(pic.width, pic.height));
    UINT w = max(1u, UINT(pic.width * scale)), h = max(1u, UINT(pic.height * scale));
    if (size_t(w) * h > budget) {
        pic.error = "Image memory limit reached.";
        return false;
    }
    ComPtr<IWICBitmapScaler> scaler;
    IWICBitmapSource *src = frame.Get();
    if (scale < 1) {
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(src, w, h, WICBitmapInterpolationModeLinear)))
            return false;
        src = scaler.Get();
    }
    if (FAILED(factory->CreateFormatConverter(&convert)) ||
        FAILED(convert->Initialize(src, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                   WICBitmapPaletteTypeCustom)))
        return false;
    vector<BYTE> bytes(w * h * 4);
    if (FAILED(convert->CopyPixels(nullptr, w * 4, UINT(bytes.size()), bytes.data())))
        return false;
    pic.texture = imgui_window::upload_rgba(bytes.data(), w, h);
    if (!pic.texture)
        return false;
    budget -= w * h;
    if (stat_ok)
        pic_cache.put(path, size, mtime, pic.texture, pic.width, pic.height);
    return true;
}
string trimLine(string s) {
    auto start = s.find_first_not_of(" \t\r");
    return start == s.npos ? string{} : s.substr(start, s.find_last_not_of(" \t\r") - start + 1);
}
vector<string> cells(const string &row) {
    vector<string> values;
    istringstream stream(row.substr(row.starts_with('|') ? 1 : 0));
    string field;
    while (getline(stream, field, '|') && values.size() < 16)
        values.push_back(trimLine(field));
    return values;
}
} // namespace
void Artifact::releaseCache() { pic_cache = {}; }
void Artifact::clear() {
    float saved = width;
    *this = Artifact{};
    width = saved;
    resetScroll = true;
    pixelBudget = 16 * 1024 * 1024;
}
void Artifact::picture(const fs::path &root, const fs::path &path, string caption, bool thumb) {
    if (pictures.size() >= 8) {
        blocks.push_back({Quote, "Only the first eight images are shown."});
        return;
    }
    blocks.push_back({Image, move(caption), int(pictures.size()), thumb});
    auto &pic = pictures.emplace_back();
    auto ext = path.extension().wstring();
    CharLowerBuffW(ext.data(), DWORD(ext.size()));
    error_code ec;
    if (path.empty() || !guardrails::within(root, path))
        pic.error = "Only local workspace images are allowed.";
    else if (ext != L".jpg" && ext != L".jpeg" && ext != L".png" && ext != L".bmp" && ext != L".gif")
        pic.error = "Unsupported image format.";
    else if (!fs::is_regular_file(path, ec) || fs::file_size(path, ec) > 32 * 1024 * 1024)
        pic.error = "Missing image or file over 32 MiB.";
    else if (!decode(pic, path, pixelBudget) && pic.error.empty())
        pic.error = "Cannot decode or upload this image.";
}
void Artifact::open(const fs::path &root, const fs::path &path) {
    clear();
    visible = true;
    file = path;
    title = shortName(path);
    if (!guardrails::within(root, path)) {
        error = "Choose a file inside the current workspace.";
        return;
    }
    auto ext = path.extension().wstring();
    CharLowerBuffW(ext.data(), DWORD(ext.size()));
    if (ext != L".md" && ext != L".markdown") {
        picture(root, path, {});
        return;
    }
    error_code ec;
    if (!fs::is_regular_file(path, ec) || fs::file_size(path, ec) > 1024 * 1024) {
        error = "Missing document or file over 1 MiB.";
        return;
    }
    ifstream in(path, ios::binary);
    markdown.resize(1024 * 1024 + 1);
    in.read(markdown.data(), streamsize(markdown.size()));
    markdown.resize(size_t(in.gcount()));
    if (!in.eof() || in.bad() || !validUtf8(markdown)) {
        error = "Open a UTF-8 Markdown file up to 1 MiB.";
        markdown.clear();
        return;
    }
    if (markdown.starts_with("\xef\xbb\xbf"))
        markdown.erase(0, 3);
    parse(root);
}
void Artifact::archived(const fs::path &name, const string &data, bool image) {
    if (!image) {
        reply({}, data);
    } else {
        clear();
        visible = memoryImage = true;
        blocks.push_back({Image, {}, 0});
        auto &pic = pictures.emplace_back();
        if (!decode(pic, {}, pixelBudget, &data) && pic.error.empty())
            pic.error = "Unable to decode archived image.";
    }
    title = shortName(name) + " (archive)";
}
void Artifact::reply(const fs::path &root, const string &text) {
    clear();
    visible = true;
    title = "Agent response";
    if (text.size() > 1024 * 1024 || !validUtf8(text)) {
        error = "Cannot preview this response.";
        return;
    }
    markdown = text;
    parse(root);
}
void Artifact::chatText(const string &text, const fs::path &root) {
    if (markdown == text && chatRoot == root) return;
    clear();
    chatRoot = root;
    markdown = text;
    parse(root, true);
}
void Artifact::parse(const fs::path &root, bool chat) {
    istringstream stream(markdown);
    string raw, fence;
    bool table = false;
    while (getline(stream, raw)) {
        if (blocks.size() >= 4096) {
            blocks.push_back({Quote, "Preview truncated. Copy the original to read the entire document."});
            break;
        }
        if (!raw.empty() && raw.back() == '\r')
            raw.pop_back();
        string s = trimLine(raw);
        if (!fence.empty()) {
            if (s.starts_with(fence))
                fence.clear();
            else {
                blocks.back().text += raw;
                blocks.back().text += '\n';
            }
            continue;
        }
        if (table && s.find('|') != s.npos && blocks.back().rows.size() < 256) {
            blocks.back().rows.push_back(cells(s));
            continue;
        }
        table = false;
        if (s.empty()) {
            if (!blocks.empty() && blocks.back().kind != Space)
                blocks.push_back({Space, {}});
            continue;
        }
        if (s.starts_with("~~~") || s.starts_with("```")) {
            fence = s.substr(0, 3);
            blocks.push_back({Code, {}});
            continue;
        }
        if (s == "---" || s == "***") {
            blocks.push_back({Rule, {}});
            continue;
        }
        auto hashes = s.find_first_not_of('#');
        if (hashes >= 1 && hashes <= 6 && hashes < s.size() && s[hashes] == ' ') {
            auto label = s.substr(hashes + 1);
            if (label.size() >= 4 && label.starts_with("**") && label.ends_with("**"))
                label = label.substr(2, label.size() - 4);
            blocks.push_back({Heading, move(label), int(hashes)});
            continue;
        }
        auto end = s.find("](");
        if (s.starts_with("![") && end != s.npos && s.ends_with(')')) {
            string name = trimLine(s.substr(end + 2, s.size() - end - 3));
            if (name.size() > 1 && name.front() == '<' && name.back() == '>')
                name = name.substr(1, name.size() - 2);
            fs::path rel = fromUtf(name), path;
            if (!root.empty() && !rel.has_root_path() && name.find(':') == name.npos && name.find('\\') != 0)
                path = ((file.empty() ? root : file.parent_path()) / rel).lexically_normal();
            picture(root, path, s.substr(2, end - 2), chat);
            continue;
        }
        if (s.find('|') != s.npos && s.find("---") != s.npos && s.find_first_not_of("|-: \t") == s.npos &&
            !blocks.empty() && blocks.back().kind == Paragraph && blocks.back().text.find('|') != s.npos) {
            auto &header = blocks.back();
            header.kind = Table;
            header.rows.push_back(cells(header.text));
            table = true;
            continue;
        }
        if (s.starts_with(">"))
            blocks.push_back({Quote, trimLine(s.substr(1))});
        else if (s.starts_with("- ") || s.starts_with("* ") || s.starts_with("+ "))
            blocks.push_back({Bullet, s.substr(2)});
        else
            blocks.push_back({Paragraph, move(s)});
    }
}

// Lay out runs on a shared baseline. Text is always inert, including HTML and links.
void View::artifactText(const string &s, float w) {
    const auto origin = ui::GetCursorScreenPos();
    float x = 0, y = 0;
    bool strong = false, code = false;
    const char *p = s.data(), *end = p + s.size();
    while (p < end) {
        if (!code && end - p >= 2 && p[0] == '*' && p[1] == '*') {
            strong = !strong;
            p += 2;
            continue;
        }
        if (*p == 96) {
            code = !code;
            ++p;
            continue;
        }
        auto *font = code ? mono : strong ? bold : body;
        if (*p == ' ' || *p == '\t') {
            x += *p == ' ' ? 5.f : 16.f;
            ++p;
            continue;
        }
        const char *q = p + 1;
        while (q < end && *q != ' ' && *q != '\t' && *q != 96 &&
               (code || *q != '*' || q + 1 == end || q[1] != '*'))
            ++q;
        while (p < q) {
            const char *rest = nullptr;
            float size = font->CalcTextSizeA(font->FontSize, w - 4, 0, p, q, &rest).x;
            if (x > 0 && (rest != q || x + size > w)) {
                x = 0;
                y += 23;
            }
            if (rest <= p)
                break;
            if (code)
                dl->AddRectFilled({origin.x + x - 1, origin.y + y},
                                  {origin.x + x + size + 1, origin.y + y + 20}, tint, 3);
            dl->AddText(font, font->FontSize, {origin.x + x, origin.y + y + (code ? 1.f : 0.f)},
                        code ? accent : ink, p, rest);
            x += size;
            p = rest;
        }
        p = q;
    }
    ui::Dummy({w, y + 20});
}

void View::artifactPanel(float x, float w) {
    auto &a = artifact;
    rect(x, 54, w, bodyH - 84, panel);
    rect(x, 54, 1, bodyH - 84, line);
    rect(x + 1, 104, w - 1, 1, line);
    text(x + 18, 71, a.title.empty() ? "Artifact" : a.title, ink, bold, w - 183);
    if (button("openArt", W - 164, 63, 34, "\uE8E5", "", false, "Open Markdown or image")) {
        auto path = pick(win, L"Markdown and images\0*.md;*.markdown;*.png;*.jpg;*.jpeg;*.bmp;*.gif\0");
        if (!path.empty())
            a.open(root, path);
    }
    if (!a.file.empty() && button("refreshArt", W - 126, 63, 34, "\uE72C", "", false, "Reload file")) {
        auto path = a.file;
        a.open(root, path);
    }
    if (!a.markdown.empty() && button("sourceArt", W - 88, 63, 34, "\uE943", "", a.source, "Toggle source")) {
        a.source = !a.source;
        a.resetScroll = true;
    }
    if (button("closeArt", W - 48, 63, 34, "\uE711", "", false, "Close artifact")) {
        a.clear();
        return;
    }
    if (a.title.empty()) {
        float cx = x + w / 2, cy = bodyH * .44f;
        const string label = "Preview an artifact";
        text(cx - width(heading, label) / 2, cy - 50, label, ink, heading);
        string sub = "Open Markdown or an image from this workspace.";
        if (width(caption, sub) > w - 24)
            sub = "Open a local document or image.";
        text(cx - width(caption, sub) / 2, cy - 9, sub, muted, caption);
        if (button("chooseArt", cx - 60, cy + 32, 120, "\uE8E5", "Open file", true)) {
            auto path = pick(win, L"Markdown and images\0*.md;*.markdown;*.png;*.jpg;*.jpeg;*.bmp;*.gif\0");
            if (!path.empty())
                a.open(root, path);
        }
        return;
    }
    float top = 105;
    if (a.standalone() && a.pictures[0].texture) {
        auto &pic = a.pictures[0];
        text(x + 18, 118, to_string(pic.width) + " × " + to_string(pic.height), muted, caption, w - 182);
        const float current = a.zoom > 0 ? a.zoom : min({1.f, (w - 48) / pic.width, (bodyH - 203) / pic.height});
        ui::SetCursorScreenPos({W - 158, 112});
        ui::PushFont(caption);
        if (ui::SmallButton("Fit")) {
            a.zoom = 0;
            a.resetScroll = true;
        }
        ui::SameLine();
        if (ui::SmallButton("-"))
            a.zoom = max(.005f, current / 1.25f);
        ui::SameLine();
        if (ui::SmallButton("1:1"))
            a.zoom = 1;
        ui::SameLine();
        if (ui::SmallButton("+"))
            a.zoom = min(4.f, current * 1.25f);
        ui::PopFont();
        top += 36;
    }
    rect(x + 1, top, w - 1, bodyH - 30 - top, bg);
    ui::SetCursorScreenPos({x + 18, top + 12});
    ui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {6, 6});
    ui::BeginChild("artifactBody", {w - 26, bodyH - top - 52}, ImGuiChildFlags_None,
                   a.standalone() ? ImGuiWindowFlags_HorizontalScrollbar : ImGuiWindowFlags_None);
    if (a.resetScroll) {
        ui::SetScrollX(0);
        ui::SetScrollY(0);
        a.resetScroll = false;
    }
    renderMarkdown(a, w - 48, top);
    ui::EndChild();
    ui::PopStyleVar();
}

void View::renderMarkdown(const Artifact &a, float content, float top) {
    auto previous = dl;
    dl = ui::GetWindowDrawList();
    auto wrapped = [&](const string &s, ImFont *font, C color, float limit) {
        ui::PushFont(font);
        ui::PushStyleColor(ImGuiCol_Text, color);
        ui::PushTextWrapPos(ui::GetCursorPosX() + limit);
        ui::TextUnformatted(s.c_str());
        ui::PopTextWrapPos();
        ui::PopStyleColor();
        ui::PopFont();
    };
    if (!a.error.empty())
        wrapped(a.error, body, muted, content);
    else if (a.source)
        wrapped(a.markdown, mono, ink, content);
    else if (a.blocks.empty())
        ui::TextDisabled("Empty document");
    else
        for (const auto &block : a.blocks) {
            using A = Artifact;
            const auto &s = block.text;
            switch (block.kind) {
            case A::Space:
                ui::Dummy({1, 3});
                break;
            case A::Heading:
                wrapped(s, block.level == 1 ? heading : bold, block.level > 2 ? accent : ink, content);
                if (block.level == 1)
                    ui::Separator();
                break;
            case A::Paragraph:
                artifactText(s, content);
                break;
            case A::Rule:
                ui::Separator();
                break;
            case A::Bullet:
            case A::Quote: {
                auto p = ui::GetCursorScreenPos();
                if (block.kind == A::Bullet)
                    dl->AddCircleFilled({p.x + 6, p.y + 10}, 3, accent);
                ui::Indent(18);
                artifactText(s, content - 18);
                ui::Unindent(18);
                if (block.kind == A::Quote)
                    rect(p.x + 2, p.y, 3, ui::GetItemRectSize().y, accent, 1);
                break;
            }
            case A::Code: {
                auto p = ui::GetCursorScreenPos();
                float height = mono->CalcTextSizeA(mono->FontSize, FLT_MAX, content - 24, s.c_str()).y + 22;
                rect(p.x, p.y, content, height, panel, 7);
                ui::SetCursorScreenPos({p.x + 12, p.y + 10});
                wrapped(s, mono, ink, content - 24);
                ui::SetCursorScreenPos({p.x, p.y + height});
                ui::Dummy({1, 1});
                break;
            }
            case A::Image: {
                const auto &pic = a.pictures[block.level];
                if (!pic.texture) {
                    wrapped(block.thumb && !s.empty() ? s : pic.error, caption, muted, content);
                    break;
                }
                float factor = min(1.f, content / pic.width);
                if (block.thumb)
                    factor = min(factor, 128.f / pic.height);
                if (a.standalone())
                    factor = a.zoom > 0 ? a.zoom : min(factor, (bodyH - top - 62) / pic.height);
                float iw = pic.width * factor, ih = pic.height * factor;
                ui::SetCursorPosX(max(0.f, (content - iw) * .5f));
                if (a.standalone())
                    ui::SetCursorPosY(max(0.f, (bodyH - top - 62 - ih) * .5f));
                ui::Image(pic.texture->id, {iw, ih});
                if (!s.empty())
                    wrapped(s, caption, muted, content);
                break;
            }
            case A::Table: {
                const int columns = int(block.rows[0].size());
                ui::PushID(&block);
                if (columns > 0 && ui::BeginTable("grid", columns,
                                                  ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                                      ImGuiTableFlags_SizingStretchSame,
                                                  {content, 0})) {
                    for (size_t row = 0; row < block.rows.size(); ++row) {
                        ui::TableNextRow();
                        for (int i = 0; i < columns && i < int(block.rows[row].size()); ++i) {
                            ui::TableSetColumnIndex(i);
                            wrapped(block.rows[row][i], row ? caption : bold, row ? ink : accent,
                                    max(1.f, ui::GetContentRegionAvail().x));
                        }
                    }
                    ui::EndTable();
                }
                ui::PopID();
                break;
            }
            }
        }
    dl = previous;
}
