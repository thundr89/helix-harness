#pragma once
#include "translator.hpp"
#include "backend_registry.hpp"
#include "i18n/catalog.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <helix/permission_manager.hpp>

// CFG-03: user profile. Identified by a stable id ("custom:N"); the name is only a label.
struct CustomProfile {
    std::string id, name, instructions;
    std::vector<std::string> actions; // subset of kProfileActions
};
inline const std::vector<std::string> &profileActions() {
    static const std::vector<std::string> a{"build", "test", "check"}; // global ceiling
    return a;
}
inline bool builtinProfile(const std::string &n) {
    return n == "HELIX-Engine" || n == "CoD1-GSC" || n == "General";
}
inline std::string escapeField(const std::string &s) {
    std::string o;
    for (char c : s)
        o += c == '\\' ? "\\\\" : c == '\n' ? "\\n" : c == '\r' ? "" : std::string(1, c);
    return o;
}
inline std::string unescapeField(const std::string &s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] == '\\' && i + 1 < s.size()) {
            ++i;
            o += s[i] == 'n' ? '\n' : s[i];
        } else
            o += s[i];
    return o;
}

struct Preferences {
    using TextKey = helix::i18n::Key;
    helix::i18n::Language uiLanguage = helix::i18n::Language::English;
    const char *tr(TextKey key) const { return helix::i18n::lookup(uiLanguage, key); }

    bool dark = false, sidebar = true, sideChat = true, showMetrics = true, showMonitor = false;
    bool agentMode = true, thinking = false, whitespace = false, syntax = true;
    bool externalGit = false, powershell = false;
    bool cpuRanker = false;
    bool buildTriage = true;
    bool changeReview = true;
    bool gitTriage = true;
    local::TranslationPack activeTranslation = local::TranslationPack::Hungarian;
    bool translatePreviews = true; // LANG-01: persistent switch for all HU<->EN previews
    int fontSize = 18, tabSize = 4;
    int steps = 8, timeout = 180, agentTokens = 2048, chatTokens = 4096;
    float temperature = 0.2f;
    std::string profile = "HELIX-Engine";
    size_t providerIndex = 0;
    std::map<std::string, helix::ui_backend::Selection> models;
    std::map<std::string, std::string> modelDirs; // CFG-02: default model folder per provider id
    std::vector<CustomProfile> customProfiles;

    struct Mcp {
        std::string model, workspace, cli, python;
        int client = 0;
        bool operator==(const Mcp &) const = default;
    } mcp;

    const CustomProfile *custom(const std::string &key) const {
        for (const auto &c : customProfiles)
            if (c.id == key)
                return &c;
        return nullptr;
    }
    bool profileKnown(const std::string &key) const { return builtinProfile(key) || custom(key); }
    std::string profileLabel(const std::string &key) const {
        auto *c = custom(key);
        return c ? c->name : key;
    }
    // Returns an empty string when valid, else the problem. `self` is the id being edited.
    std::string validateProfile(const CustomProfile &c) const {
        if (c.name.empty() || c.name.size() > 48)
            return "Name must be 1-48 characters.";
        for (unsigned char ch : c.name)
            if (ch < 32)
                return "Name contains control characters.";
        auto lower = [](std::string s) {
            for (auto &ch : s)
                ch = (char)std::tolower((unsigned char)ch);
            return s;
        };
        if (builtinProfile(c.name) || lower(c.name) == "helix-engine" || lower(c.name) == "cod1-gsc" ||
            lower(c.name) == "general")
            return "This name is used by a built-in profile.";
        for (const auto &o : customProfiles)
            if (o.id != c.id && lower(o.name) == lower(c.name))
                return "Another profile already uses this name.";
        if (c.instructions.find_first_not_of(" \t\r\n") == std::string::npos || c.instructions.size() > 4000)
            return "Instructions must be 1-4000 characters.";
        for (const auto &a : c.actions)
            if (std::find(profileActions().begin(), profileActions().end(), a) == profileActions().end())
                return "Unknown build target: " + a;
        return {};
    }
    std::string firstProfileError() const {
        for (const auto &c : customProfiles)
            if (auto e = validateProfile(c); !e.empty())
                return e;
        return {};
    }
    // A custom profile can only narrow the global action set, never widen it.
    helix::ProfileConfig resolveProfile(const std::string &key) const {
        if (auto *c = custom(key)) {
            helix::ProfileConfig r{c->name, c->instructions, {}};
            for (const auto &a : c->actions)
                if (std::find(profileActions().begin(), profileActions().end(), a) != profileActions().end())
                    r.allowed_helix_actions.push_back(a);
            return r;
        }
        return helix::get_builtin_profile(key); // unknown keys fall back to HELIX-Engine
    }

    Preferences() {
        for (auto &p : helix::ui_backend::providers())
            models.emplace(p.id, p.defaults());
    }
    const auto &provider() const { return helix::ui_backend::providers().at(providerIndex); }
    auto &model() { return models.at(provider().id); }
    const auto &model() const { return models.at(provider().id); }

    // Existing settings.txt readers consume only the first three lines.
    void write(std::ostream &out) const {
        out << "ui-v1 " << sidebar << ' ' << sideChat << ' ' << showMetrics << ' ' << agentMode << ' '
            << whitespace << ' ' << syntax << ' ' << fontSize << ' ' << tabSize << ' ' << steps << ' '
            << timeout << ' ' << agentTokens << ' ' << chatTokens << ' ' << temperature << ' ' << profile
            << ' ' << provider().id << ' ' << showMonitor << ' ' << externalGit << ' ' << powershell
            << ' ' << translatePreviews << ' ' << helix::i18n::code(uiLanguage) << ' ' << local::translationCode(activeTranslation) << '\n';
        out << "cpu-ranker " << cpuRanker << '\n';
        out << "build-triage " << buildTriage << '\n';
        out << "change-review " << changeReview << '\n';
        out << "git-triage " << gitTriage << '\n';
        out << "mcp " << mcp.client << ' ' << std::quoted(mcp.model) << ' ' << std::quoted(mcp.workspace)
            << ' ' << std::quoted(mcp.cli) << ' ' << std::quoted(mcp.python) << '\n';
        for (const auto &[id, m] : models) {
            out << id << ' ' << std::quoted(m.model) << ' ' << m.context;
            for (const auto &[key, val] : m.values)
                out << ' ' << key << ' ' << std::quoted(val);
            out << '\n';
        }
        // Older readers skip these rows (their context field does not parse).
        for (const auto &[id, dir] : modelDirs)
            if (!dir.empty())
                out << "mdir " << id << ' ' << std::quoted(dir) << '\n';
        for (const auto &c : customProfiles) {
            out << "cprof " << c.id << ' ' << std::quoted(escapeField(c.name)) << ' '
                << std::quoted(escapeField(c.instructions));
            for (const auto &a : c.actions)
                out << ' ' << a;
            out << '\n';
        }
    }
    void read(std::istream &in) {
        std::string row, version, id;
        if (!std::getline(in, row))
            return;
        std::istringstream ui(row);
        Preferences p = *this;
        p.cpuRanker = false;
        p.buildTriage = true;
        p.changeReview = true;
        p.gitTriage = true;
        if (!(ui >> version >> p.sidebar >> p.sideChat >> p.showMetrics >> p.agentMode >> p.whitespace >>
              p.syntax >> p.fontSize >> p.tabSize >> p.steps >> p.timeout >> p.agentTokens >> p.chatTokens >>
              p.temperature >> p.profile >> id) ||
            version != "ui-v1" || !std::isfinite(p.temperature))
            return;
        bool mon = false;
        if (ui >> mon)
            p.showMonitor = mon;
        ui >> p.externalGit >> p.powershell;
        // LANG-01: trailing switch; files written before it keep the default (on).
        bool tgl;
        if (ui >> tgl)
            p.translatePreviews = tgl;
        std::string locale;
        ui >> locale;
        p.uiLanguage = helix::i18n::parse(locale);
        std::string pack;
        ui >> pack;
        p.activeTranslation = local::translationPack(pack);
        p.fontSize = std::clamp(p.fontSize, 14, 24);
        p.tabSize = std::clamp(p.tabSize, 1, 8);
        p.steps = std::clamp(p.steps, 1, 32);
        p.timeout = std::clamp(p.timeout, 30, 600);
        p.agentTokens = std::clamp(p.agentTokens, 256, 8192);
        p.chatTokens = std::clamp(p.chatTokens, 256, 8192);
        p.temperature = std::clamp(p.temperature, 0.f, 1.5f);
        const auto &list = helix::ui_backend::providers();
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].id == id)
                p.providerIndex = i;
        while (std::getline(in, row)) {
            std::istringstream line(row);
            if (row.starts_with("cpu-ranker ")) {
                p.cpuRanker = row == "cpu-ranker 1";
                continue;
            }
            if (row.starts_with("build-triage ")) {
                p.buildTriage = row == "build-triage 1";
                continue;
            }
            if (row.starts_with("change-review ")) {
                p.changeReview = row == "change-review 1";
                continue;
            }
            if (row.starts_with("git-triage ")) {
                p.gitTriage = row == "git-triage 1";
                continue;
            }
            if (row.starts_with("mcp ")) {
                Mcp m;
                std::string tag;
                if (line >> tag >> m.client >> std::quoted(m.model) >> std::quoted(m.workspace)
                         >> std::quoted(m.cli) >> std::quoted(m.python) && m.client >= 0 && m.client < 4)
                    p.mcp = std::move(m);
                continue;
            }
            if (row.starts_with("cprof ")) {
                std::string tag, pid, nm, ins, act;
                if (line >> tag >> pid >> std::quoted(nm) >> std::quoted(ins) && pid.starts_with("custom:")) {
                    CustomProfile c{pid, unescapeField(nm), unescapeField(ins), {}};
                    while (line >> act)
                        if (std::find(profileActions().begin(), profileActions().end(), act) != profileActions().end())
                            c.actions.push_back(act);
                    if (p.validateProfile(c).empty())
                        p.customProfiles.push_back(std::move(c));
                }
                continue;
            }
            if (row.starts_with("mdir ")) {
                std::string tag, dirId, dir;
                if (line >> tag >> dirId >> std::quoted(dir) && p.models.count(dirId))
                    p.modelDirs[dirId] = dir;
                continue;
            }
            std::string name, key, val;
            int context;
            if (!(line >> id >> std::quoted(name) >> context))
                continue;
            for (auto &backend : list) {
                if (backend.id != id)
                    continue;
                auto &m = p.models.at(id);
                m.model = name;
                if (context == 8192 || context == 16384 || context == 32768 || context == 65536)
                    m.context = context;
                while (line >> key >> std::quoted(val))
                    if (backend.id != "basalt" && key == "endpoint")
                        m.values[key] = val;
                    else for (auto &option : backend.options)
                        if (option.key == key && std::find(option.choices.begin(), option.choices.end(),
                                                           val) != option.choices.end())
                            m.values[key] = val;
            }
        }
        if (!p.profileKnown(p.profile))
            p.profile = "HELIX-Engine"; // legacy/unknown/deleted profile fallback
        *this = std::move(p);
    }
};
