#include <windows.h>
#include "view.hpp"
#include "image_store.hpp"
#include <cmath>

namespace {
bool validUtf8(const string &s) {
    return s.find('\0') == s.npos &&
           (s.empty() ||
            MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0) > 0);
}
// IDE-03: decoding and the texture cache now live in imgstore, shared with
// the IDE image viewer. This adapter keeps Artifact's Picture shape; the
// decoder's specific errors (budget, dimensions) propagate, and generic
// failures stay empty so each caller keeps its own fallback wording.
bool decode(Artifact::Picture &pic, const fs::path &path, size_t &budget, const string *data = nullptr) {
    imgstore::Image img;
    bool ok = data ? imgstore::decodeMemory(*data, img, budget)
                   : imgstore::decode(path, img, budget);
    if (!ok) {
        if (!img.error.empty() && pic.error.empty())
            pic.error = img.error;
        return false;
    }
    pic.texture = std::move(img.texture);
    pic.width = img.width;
    pic.height = img.height;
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
void Artifact::releaseCache() { imgstore::clear(); }
void Artifact::clear() {
    float saved = width;
    *this = Artifact{};
    width = saved;
    resetScroll = true;
    pixelBudget = 16 * 1024 * 1024;
}
void Artifact::picture(const fs::path &root, const fs::path &path, string caption, bool thumb) {
    if (pictures.size() >= 8) {
        blocks.push_back({Quote, uiText(UiKey::UiOnlyTheFirstEightImages)});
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
    title = shortName(name) + uiText(UiKey::ArchiveSuffix);
}
void Artifact::reply(const fs::path &root, const string &text) {
    clear();
    visible = true;
    title = uiText(UiKey::UiAgentResponse);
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
    bool table = false, markdownFence = false, embeddedFence = false;
    while (getline(stream, raw)) {
        if (blocks.size() >= 4096) {
            blocks.push_back({Quote, uiText(UiKey::UiPreviewTruncatedCopyTheOriginal)});
            break;
        }
        if (!raw.empty() && raw.back() == '\r')
            raw.pop_back();
        string s = trimLine(raw);
        if (!fence.empty()) {
            // A language tag is never a closing delimiter. In a Markdown file
            // quoted by the agent, preserve both delimiters of an inner sample
            // even if the agent reused the outer fence length.
            if (s.starts_with(fence)) {
                const auto end = s.find_first_not_of(fence.front());
                if (end == string::npos) {
                    if (!embeddedFence) {
                        fence.clear();
                        continue;
                    }
                    embeddedFence = false;
                } else if (markdownFence && end == fence.size()) {
                    embeddedFence = true;
                }
            }
            blocks.back().text += raw;
            blocks.back().text += '\n';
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
            fence = s.substr(0, s.find_first_not_of(s.front()));
            const auto language = trimLine(s.substr(fence.size()));
            markdownFence = language == "markdown" || language == "md";
            embeddedFence = false;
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
void View::artifactText(const string &s, float w, ChatSelection *selection) {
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
            const float space = *p == ' ' ? 5.f : 16.f;
            if (selection)
                selection->run({origin.x + x, origin.y + y}, font, font->FontSize, p, p + 1, space, 20.f);
            x += space;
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
            if (selection)
                selection->run({origin.x + x, origin.y + y}, font, font->FontSize, p, rest, size, 20.f);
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
    text(x + 18, 71, a.title.empty() ? uiText(UiKey::UiArtifact) : a.title, ink, bold, w - 183);
    if (button("openArt", W - 164, 63, 34, "\uE8E5", "", false, uiText(UiKey::UiOpenMarkdownOrImage))) {
        auto path = pick(win, L"Markdown and images\0*.md;*.markdown;*.png;*.jpg;*.jpeg;*.bmp;*.gif\0");
        if (!path.empty())
            a.open(root, path);
    }
    if (!a.file.empty() && button("refreshArt", W - 126, 63, 34, "\uE72C", "", false, uiText(UiKey::UiReloadFile))) {
        auto path = a.file;
        a.open(root, path);
    }
    if (!a.markdown.empty() && button("sourceArt", W - 88, 63, 34, "\uE943", "", a.source, uiText(UiKey::UiToggleSource))) {
        a.source = !a.source;
        a.resetScroll = true;
    }
    if (button("closeArt", W - 48, 63, 34, "\uE711", "", false, uiText(UiKey::UiCloseArtifact))) {
        a.clear();
        return;
    }
    if (a.title.empty()) {
        float cx = x + w / 2, cy = bodyH * .44f;
        const string label = uiText(UiKey::UiPreviewAnArtifact);
        text(cx - width(heading, label) / 2, cy - 50, label, ink, heading);
        string sub = uiText(UiKey::UiOpenMarkdownOrAnImage);
        if (width(caption, sub) > w - 24)
            sub = uiText(UiKey::UiOpenALocalDocumentOr);
        text(cx - width(caption, sub) / 2, cy - 9, sub, muted, caption);
        if (button("chooseArt", cx - 60, cy + 32, 120, "\uE8E5", uiText(UiKey::UiOpenFile), true)) {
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
        if (ui::SmallButton(uiText(UiKey::UiFit))) {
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

void View::renderMarkdown(const Artifact &a, float content, float top, ChatSelection *selection) {
    auto previous = dl;
    dl = ui::GetWindowDrawList();
    auto wrapped = [&](const string &s, ImFont *font, C color, float limit) {
        ui::PushFont(font);
        ui::PushStyleColor(ImGuiCol_Text, color);
        ui::PushTextWrapPos(ui::GetCursorPosX() + limit);
        ui::TextUnformatted(s.c_str());
        if (selection)
            selection->wrapped(ui::GetItemRectMin(), font, ui::GetFontSize(), limit, s);
        ui::PopTextWrapPos();
        ui::PopStyleColor();
        ui::PopFont();
    };
    if (!a.error.empty())
        wrapped(i18n::diagnostic(a.error), body, muted, content);
    else if (a.source)
        wrapped(a.markdown, mono, ink, content);
    else if (a.blocks.empty())
        ui::TextDisabled(uiText(UiKey::UiEmptyDocument));
    else
        for (const auto &block : a.blocks) {
            if (selection && &block != &a.blocks.front() && block.kind != Artifact::Space)
                selection->separator("\n");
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
                artifactText(s, content, selection);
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
                artifactText(s, content - 18, selection);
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
                    wrapped(block.thumb && !s.empty() ? s : i18n::diagnostic(pic.error), caption, muted, content);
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
                            if (selection && (row || i)) selection->separator(i ? "\t" : "\n");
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
