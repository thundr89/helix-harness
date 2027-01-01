// Smoke test for the cod1 syntax definitions: every regex must compile, extensions must map,
// and the colorizer must classify representative samples from THE DARK BOOK OF COD.
#include <TextEditor.h>
#include <cstdio>
#include <regex>
#include "../ui/cod1_syntax.hpp"
#include "../ui/syntax_pack.hpp"

static int failures = 0;
static void check(bool ok, const char *what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    failures += !ok;
}

int main(int argc,char **argv) {
    if (argc==2 && std::string(argv[1])=="--missing") {
        return !syntax_pack::module() && syntax_pack::get(4).mName=="Text" ? 0 : 1;
    }
    check(syntax_pack::module()!=nullptr,"syntax DLL loads");
    for(auto [ext,id]:{std::pair{"x.cpp",1},{"x.c",2},{"x.CS",3},{"x.py",4},{"x.gsc",9},{"x.unknown",0}}) {
        check(syntax_pack::detect(ext)==id,ext);
        TextEditor editor;
        editor.SetLanguageDefinition(syntax_pack::get(id));
        check((id==0)==(editor.GetLanguageDefinition().mName=="Text"),"definition copied");
    }
    check(syntax_pack::get(4).mKeywords.contains("def"),"Python def");
    check(syntax_pack::get(3).mKeywords.contains("namespace"),"C# namespace");
    check(syntax_pack::get(1).mKeywords.contains("class"),"C++ class");
    check(syntax_pack::get(2).mKeywords.contains("struct"),"C struct");
    for (auto *l : cod1::allLanguages()) {
        bool ok = true;
        try {
            for (auto &r : l->mTokenRegexStrings)
                std::regex(r.first, std::regex_constants::optimize);
        } catch (const std::regex_error &e) {
            ok = false;
            std::printf("regex error in %s: %s\n", l->mName.c_str(), e.what());
        }
        check(ok, l->mName.c_str());
    }
    struct Case { const char *path; bool expect; };
    for (auto c : {Case{"maps/mp/gametypes/dm.gsc", true}, Case{"ui_mp/team.MENU", true}, Case{"mp/codmaps.arena", true},
                   Case{"scripts/x.shader", true}, Case{"fx/a.efx", true}, Case{"m.map", true}, Case{"localizedstrings/menu.str", true},
                   Case{"soundaliases/iw_sound.csv", true}, Case{"default_mp.cfg", true}, Case{"weapons/sp/colt", true},
                   Case{"vehicles/panzeriv", true}, Case{"a.pk3", false}, Case{"a.bsp", false}, Case{"a.cpp", false}, Case{"README", false}}) {
        cod1::Kind k;
        check(cod1::detect(c.path, k) == c.expect, c.path);
    }
    // Colorize real samples (without a UI): SetLanguageDefinition + SetText compile the regexes
    // and the colorizer runs lazily in Render, so here we only verify the editor accepts them.
    TextEditor ed;
    check(cod1::apply(ed, "x.gsc"), "apply gsc");
    ed.SetText("main()\n{\n\tself endon(\"death\");\n\tlevel thread maps\\_utility::exploder(1);\n\tprecacheModel(\"xmodel/x\");\n\tiprintln(&\"GAME_X\");\n}\n");
    check(ed.GetTotalLines() == 8, "gsc text loaded");
    check(cod1::language(cod1::Kind::Gsc).mIdentifiers.count("PRECACHEMODEL") == 1, "engine call table (case-insensitive)");
    check(cod1::language(cod1::Kind::Gsc).mKeywords.count("WAITTILL") == 1, "keywords upper-cased");
    check(cod1::language(cod1::Kind::Gsc).mIdentifiers.size() >= 340, "349 engine calls loaded");
    // Mirror of TextEditor::ColorizeInternal's token loop for single-line samples.
    auto classify = [](cod1::Kind kind, const std::string &text, const std::string &token) {
        const auto &def = cod1::language(kind);
        std::vector<std::pair<std::regex, TextEditor::PaletteIndex>> rx;
        for (auto &r : def.mTokenRegexStrings) rx.emplace_back(std::regex(r.first, std::regex_constants::optimize), r.second);
        const char *first = text.data(), *last = text.data() + text.size();
        while (first != last) {
            bool matched = false;
            for (auto &[re, color] : rx) {
                std::cmatch m;
                if (!std::regex_search(first, last, m, re, std::regex_constants::match_continuous)) continue;
                std::string tok(m[0].first, m[0].second);
                auto c = color;
                if (c == TextEditor::PaletteIndex::Identifier) {
                    std::string id = tok;
                    if (!def.mCaseSensitive) for (auto &ch : id) ch = char(toupper((unsigned char)ch));
                    if (def.mKeywords.count(id)) c = TextEditor::PaletteIndex::Keyword;
                    else if (def.mIdentifiers.count(id)) c = TextEditor::PaletteIndex::KnownIdentifier;
                    else if (def.mPreprocIdentifiers.count(id)) c = TextEditor::PaletteIndex::PreprocIdentifier;
                }
                if (tok == token) return c;
                first = m[0].second;
                matched = true;
                break;
            }
            if (!matched) ++first;
        }
        return TextEditor::PaletteIndex::Max;
    };
    using PI = TextEditor::PaletteIndex;
    using K = cod1::Kind;
    check(classify(K::Gsc, "self endon(\"death\");", "self") == PI::Keyword, "gsc: self keyword");
    check(classify(K::Gsc, "self endon(\"death\");", "endon") == PI::Keyword, "gsc: endon keyword");
    check(classify(K::Gsc, "precacheModel(\"x\");", "precacheModel") == PI::KnownIdentifier, "gsc: engine call");
    check(classify(K::Gsc, "PRECACHEMODEL(\"x\");", "PRECACHEMODEL") == PI::KnownIdentifier, "gsc: case-insensitive call");
    check(classify(K::Gsc, "level thread maps\\_utility::exploder(1);", "maps\\_utility::exploder") == PI::PreprocIdentifier, "gsc: path::func");
    check(classify(K::Gsc, "iprintln(&\"GAME_X\");", "&\"GAME_X\"") == PI::CharLiteral, "gsc: localized ref");
    check(classify(K::Gsc, "self endon(\"death\");", "\"death\"") == PI::String, "gsc: string");
    check(classify(K::Gsc, "#using_animtree(\"generic_human\");", "#using_animtree") == PI::Preprocessor, "gsc: #using_animtree");
    check(classify(K::Gsc, "self setanim(%stand_idle);", "%stand_idle") == PI::PreprocIdentifier, "gsc: %anim token");
    check(classify(K::Gsc, "thread [[level.cb]]();", "thread") == PI::Keyword, "gsc: thread");
    check(classify(K::Shader, "blendFunc blend", "blendFunc") == PI::Keyword, "shader: directive");
    check(classify(K::Shader, "map gfx/hud/hud@health_bar.tga", "gfx/hud/hud@health_bar.tga") == PI::String, "shader: path");
    check(classify(K::Shader, "blendFunc GL_ONE GL_ONE", "GL_ONE") == PI::KnownIdentifier, "shader: GL factor");
    check(classify(K::Map, "( 344 -88 144 ) ( 328 -88 144 ) ( 328 -96 144 ) common/caulk 0 0 0 0.25", "common/caulk") == PI::KnownIdentifier, "map: tool shader");
    check(classify(K::Map, "\"classname\" \"worldspawn\"", "\"classname\"") == PI::KnownIdentifier, "map: key");
    check(classify(K::Map, "\"classname\" \"worldspawn\"", "\"worldspawn\"") == PI::Keyword, "map: entity class");
    check(classify(K::Menu, "type ITEM_TYPE_BUTTON", "ITEM_TYPE_BUTTON") == PI::KnownIdentifier, "menu: constant");
    check(classify(K::Menu, "text \"@MPUI_ALLIES\"", "\"@MPUI_ALLIES\"") == PI::String, "menu: string");
    check(classify(K::Menu, "name @MPUI_ALLIES", "@MPUI_ALLIES") == PI::CharLiteral, "menu: localized ref");
    check(classify(K::Efx, "Particle", "Particle") == PI::Keyword, "efx: emitter");
    check(classify(K::Str, "LANG_ENGLISH \"Objectives Updated\"", "LANG_ENGLISH") == PI::Keyword, "str: LANG_ENGLISH");
    check(classify(K::Csv, "name,sequence,file", "sequence") == PI::KnownIdentifier, "csv: header column");
    check(classify(K::Csv, "a,b,music/mainmenu1.mp3,1.25", "music/mainmenu1.mp3") == PI::String, "csv: path");
    check(classify(K::Cfg, "bind MOUSE1 +attack", "+attack") == PI::KnownIdentifier, "cfg: +command");
    check(classify(K::Cfg, "seta r_mode 3", "seta") == PI::Keyword, "cfg: seta");
    check(classify(K::Record, "WEAPONFILE\\displayName\\COLT", "displayName") == PI::KnownIdentifier, "record: key");
    std::printf("%s\n", failures ? "FAILED" : "ALL PASSED");
    return failures != 0;
}
