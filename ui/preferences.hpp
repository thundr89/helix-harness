#pragma once
#include "backend_registry.hpp"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

struct Preferences {
    bool dark = false, sidebar = true, sideChat = true, showMetrics = true, showMonitor = false;
    bool agentMode = true, thinking = false, whitespace = false, syntax = true;
    bool externalGit = false, powershell = false;
    int fontSize = 18, tabSize = 4;
    int steps = 8, timeout = 180, agentTokens = 2048, chatTokens = 4096;
    float temperature = 0.2f;
    std::string profile = "HELIX-Engine";
    size_t providerIndex = 0;
    std::map<std::string, helix::ui_backend::Selection> models;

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
            << ' ' << provider().id << ' ' << showMonitor << ' ' << externalGit << ' ' << powershell << '\n';
        for (const auto &[id, m] : models) {
            out << id << ' ' << std::quoted(m.model) << ' ' << m.context;
            for (const auto &[key, val] : m.values)
                out << ' ' << key << ' ' << std::quoted(val);
            out << '\n';
        }
    }
    void read(std::istream &in) {
        std::string row, version, id;
        if (!std::getline(in, row))
            return;
        std::istringstream ui(row);
        Preferences p = *this;
        if (!(ui >> version >> p.sidebar >> p.sideChat >> p.showMetrics >> p.agentMode >> p.whitespace >>
              p.syntax >> p.fontSize >> p.tabSize >> p.steps >> p.timeout >> p.agentTokens >> p.chatTokens >>
              p.temperature >> p.profile >> id) ||
            version != "ui-v1" || !std::isfinite(p.temperature))
            return;
        bool mon = false;
        if (ui >> mon)
            p.showMonitor = mon;
        ui >> p.externalGit >> p.powershell;
        if (p.profile != "HELIX-Engine" && p.profile != "CoD1-GSC" && p.profile != "General")
            p.profile = "HELIX-Engine";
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
                    for (auto &option : backend.options)
                        if (option.key == key && std::find(option.choices.begin(), option.choices.end(),
                                                           val) != option.choices.end())
                            m.values[key] = val;
            }
        }
        *this = std::move(p);
    }
};
