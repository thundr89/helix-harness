#include "cod1_syntax.hpp"
#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string>
#include <utility>

namespace cod1 {
namespace {
using L = TextEditor::LanguageDefinition;
using P = TextEditor::PaletteIndex;

std::string up(std::string s) {
    for (auto &c : s)
        c = char(std::toupper((unsigned char)c));
    return s;
}
// Definitions are case-insensitive (GSC and the text formats ignore case), and the editor
// upper-cases identifiers before the lookup, so every set holds upper-case names.
void keywords(L &l, std::initializer_list<const char *> names) {
    for (auto *n : names)
        l.mKeywords.insert(up(n));
}
void known(L &l, std::initializer_list<const char *> names) {
    for (auto *n : names)
        l.mIdentifiers.insert({up(n), TextEditor::Identifier()});
}
void rule(L &l, const char *regex, P color) { l.mTokenRegexStrings.emplace_back(regex, color); }
void slashComments(L &l) {
    l.mCommentStart = "/*";
    l.mCommentEnd = "*/";
    l.mSingleLineComment = "//";
}
L base(const char *name) {
    L l;
    l.mName = name;
    l.mCaseSensitive = false;
    return l;
}
void commonTail(L &l) {
    rule(l, R"(0[xX][0-9a-fA-F]+)", P::Number);
    rule(l, R"(-?[0-9]+(\.[0-9]*)?([eE][+-]?[0-9]+)?)", P::Number);
    rule(l, R"(\.[0-9]+)", P::Number);
    rule(l, R"([a-zA-Z_][a-zA-Z0-9_]*)", P::Identifier);
    rule(l, R"([\[\]\{\}\!\%\^\&\*\(\)\-\+\=\~\|\<\>\?\/\;\,\.:\\])", P::Punctuation);
}
const char *const kPath = R"([A-Za-z0-9_@$-]+(\.[A-Za-z0-9_@$-]+)*(/[A-Za-z0-9_@.$-]+)+)";

L makeGsc() {
    L l = base("CoD1 GSC");
    slashComments(l);
    keywords(l, {"if", "else", "while", "for", "switch", "case", "default", "break", "continue", "return",
                 "thread", "wait", "waittill", "waittillmatch", "waittillframeend", "notify", "endon",
                 "undefined", "true", "false", "self", "level", "game", "anim"});
    static const char *const calls[] = {
#include "cod1_gsc_calls.inc"
    };
    for (auto *c : calls)
        l.mIdentifiers.insert({up(c), TextEditor::Identifier()});
    rule(l, R"(&"(\\.|[^"])*")", P::CharLiteral);                 // localized string reference
    rule(l, R"(L?"(\\.|[^"])*")", P::String);
    rule(l, R"(#[a-zA-Z_]+)", P::Preprocessor);                   // #using_animtree, #animtree
    rule(l, R"(%[a-zA-Z_][a-zA-Z0-9_]*)", P::PreprocIdentifier);  // %anim tokens
    rule(l, R"([a-zA-Z_][a-zA-Z0-9_]*(\\[a-zA-Z_][a-zA-Z0-9_]*)*::[a-zA-Z_][a-zA-Z0-9_]*)",
         P::PreprocIdentifier);                                   // path\file::func
    rule(l, R"(::[a-zA-Z_][a-zA-Z0-9_]*)", P::PreprocIdentifier); // function pointer
    commonTail(l);
    return l;
}

L makeMenu() {
    L l = base("CoD1 menu / arena");
    slashComments(l);
    keywords(l, {"menuDef", "itemDef", "onOpen", "onClose", "onESC", "onFocus", "leaveFocus", "mouseEnter",
                 "mouseExit", "action", "execKey", "open", "close", "exec", "scriptMenuResponse", "setcolor",
                 "setdvar", "fullscreen", "visible"});
    known(l, {"name", "rect", "type", "text", "style", "border", "bordercolor", "forecolor", "backcolor",
              "focuscolor", "disablecolor", "textfont", "textscale", "textalign", "textalignx",
              "textaligny", "group", "dvar", "cvar", "background", "decoration", "ownerdraw", "exp",
              "map", "longname", "gametype"});
    rule(l, R"(L?"(\\.|[^"])*")", P::String);
    rule(l, R"(#[a-zA-Z_]+)", P::Preprocessor); // #include, #define
    rule(l, R"(@[A-Za-z0-9_]+)", P::CharLiteral); // localized .str reference
    rule(l, R"((ITEM|WINDOW|FEEDER|CG|UI|ALIGN|TEXTSTYLE)_[A-Z0-9_]+)", P::KnownIdentifier);
    commonTail(l);
    return l;
}

L makeShader() {
    L l = base("CoD1 shader");
    slashComments(l);
    keywords(l, {"surfaceparm", "cull", "sort", "polygonoffset", "nomipmaps", "nopicmip", "skyparms",
                 "q3map_surfacelight", "q3map_globaltexture", "deformvertexes", "map", "clampmap",
                 "animmap", "blendfunc", "rgbgen", "alphagen", "alphafunc", "tcmod", "tcgen",
                 "depthwrite", "depthfunc"});
    known(l, {"nodraw", "nonsolid", "playerclip", "monsterclip", "trans", "sky", "metal", "wood", "foliage",
              "none", "disable", "front", "back", "portal", "opaque", "banner", "underwater", "additive",
              "nearest", "blend", "add", "filter", "identity", "identitylighting", "vertex", "exactvertex",
              "entity", "wave", "gt0", "lt128", "ge128", "scroll", "scale", "rotate", "turb", "stretch",
              "base", "lightmap", "environment", "equal", "lequal", "autosprite", "bulge"});
    rule(l, R"(\$[a-zA-Z_]+)", P::PreprocIdentifier); // $lightmap, $whiteimage
    rule(l, R"(GL_[A-Z_]+)", P::KnownIdentifier);
    rule(l, kPath, P::String);
    commonTail(l);
    return l;
}

L makeEfx() {
    L l = base("CoD1 effect (.efx)");
    slashComments(l);
    keywords(l, {"Particle", "OrientedParticle", "Line", "Tail", "Cylinder", "Light", "Sound", "FxRunner",
                 "CameraShake"});
    known(l, {"count", "life", "velocity", "size", "alpha", "shaders"});
    rule(l, R"(L?"(\\.|[^"])*")", P::String);
    commonTail(l);
    return l;
}

L makeMap() {
    L l = base("CoD1 Radiant map");
    slashComments(l);
    keywords(l, {"brush", "patchDef5", "patchTerrainDef3"});
    rule(l, R"re("(worldspawn|script_brushmodel|script_model|script_origin|trigger_multiple|trigger_once|trigger_hurt|trigger_damage|trigger_use|misc_mg42|misc_turret|info_notnull|light|func_door|func_rotating|func_group|func_cullgroup|mp_[a-z_]+|actor_[a-z0-9_]+|node_[a-z_]+|weapon_[a-z0-9_]+|item_[a-z0-9_]+)")re",
         P::Keyword);
    rule(l, R"re("(classname|origin|angles|model|target|targetname|spawnflags|count|script_[a-z_]+)")re",
         P::KnownIdentifier);
    rule(l, R"(L?"(\\.|[^"])*")", P::String);
    rule(l, R"(common/[A-Za-z0-9_]+)", P::KnownIdentifier); // tool shaders (caulk, clip, hint, ...)
    rule(l, kPath, P::String);
    commonTail(l);
    return l;
}

L makeStr() {
    L l = base("CoD1 string table (.str)");
    slashComments(l);
    keywords(l, {"VERSION", "CONFIG", "REFERENCE", "FILENOTES", "ENDMARKER"});
    rule(l, R"(LANG_[A-Za-z]+)", P::Keyword);
    rule(l, R"(L?"(\\.|[^"])*")", P::String);
    commonTail(l);
    return l;
}

L makeCsv() {
    L l = base("CoD1 table (.csv)");
    l.mSingleLineComment = "#"; // rows with an empty first column or starting with # are comments
    known(l, {"name", "sequence", "file", "vol_min", "vol_max", "pitch_min", "pitch_max", "dist_min",
              "dist_max", "channel", "type", "probability", "loop", "masterslave", "impact_type",
              "surface_type", "effect_path", "renderer", "music", "voice", "announcer", "weapon", "local",
              "auto", "body", "item", "streamed", "looping", "master", "asphalt", "bark", "brick",
              "carpet", "cloth", "concrete", "dirt", "flesh", "foliage", "glass", "grass", "gravel", "ice",
              "mud", "paper", "plaster", "rock", "sand", "snow", "water"});
    rule(l, R"(L?"(\\.|[^"])*")", P::String);
    rule(l, R"((r|cg)_[A-Za-z0-9_]+)", P::KnownIdentifier); // cvar columns (gl.csv, configure*.csv)
    rule(l, kPath, P::String);
    commonTail(l);
    return l;
}

L makeCfg() {
    L l = base("CoD1 config (.cfg)");
    slashComments(l);
    keywords(l, {"bind", "unbind", "seta", "set", "sets", "setu", "exec", "vstr", "echo", "map", "devmap"});
    rule(l, R"(L?"(\\.|[^"])*")", P::String);
    rule(l, R"([+-][a-zA-Z_]+)", P::KnownIdentifier); // +attack, -attack
    commonTail(l);
    return l;
}

L makeKeyValue() {
    L l = base("CoD1 key/value (.atr .sun .shock .camera)");
    slashComments(l);
    known(l, {"r_sunsprite_shader", "r_sunflare_shader", "r_sun_fx_position"});
    rule(l, R"(L?"(\\.|[^"])*")", P::String);
    rule(l, R"(%[a-zA-Z_][a-zA-Z0-9_]*)", P::PreprocIdentifier); // %clip tokens in animtrees
    rule(l, kPath, P::String);
    commonTail(l);
    return l;
}

// weapons/* and vehicles/*: WEAPONFILE\key\value\key\value...
L makeRecord() {
    L l = base("CoD1 weapon / vehicle record");
    slashComments(l);
    keywords(l, {"WEAPONFILE"});
    known(l, {"displayName", "damage", "minDamage", "maxDamageRange", "clipSize", "maxAmmo", "startAmmo",
              "fireTime", "reloadTime", "viewModel", "worldModel", "fireSound", "reloadSound",
              "aimDownSightTime", "moveSpeedScale", "type", "model", "turretWeapon", "turretHorizSpanLeft",
              "turretHorizSpanRight", "turretVertSpanUp", "turretVertSpanDown", "maxSpeed", "accel",
              "collisionDamage", "engineSnd", "treadFx"});
    rule(l, R"(\\)", P::Punctuation);
    rule(l, kPath, P::String);
    commonTail(l);
    return l;
}

// Text exports that start with MODEL / XMODEL_EXPORT or ANIMATION / XANIM.
L makeExport() {
    L l = base("CoD1 model / anim export");
    slashComments(l);
    keywords(l, {"MODEL", "XMODEL_EXPORT", "ANIMATION", "XANIM"});
    rule(l, R"(L?"(\\.|[^"])*")", P::String);
    commonTail(l);
    return l;
}
std::string lower(std::string s) {
    for (auto &c : s)
        c = char(std::tolower((unsigned char)c));
    return s;
}
} // namespace

const L &language(Kind kind) {
    static const L gsc = makeGsc(), menu = makeMenu(), shader = makeShader(), efx = makeEfx(), map = makeMap(),
                   str = makeStr(), csv = makeCsv(), cfg = makeCfg(), kv = makeKeyValue(), rec = makeRecord(),
                   exp = makeExport();
    switch (kind) {
    case Kind::Gsc: return gsc;
    case Kind::Menu: return menu;
    case Kind::Shader: return shader;
    case Kind::Efx: return efx;
    case Kind::Map: return map;
    case Kind::Str: return str;
    case Kind::Csv: return csv;
    case Kind::Cfg: return cfg;
    case Kind::KeyValue: return kv;
    case Kind::Record: return rec;
    default: return exp;
    }
}

std::vector<const L *> allLanguages() {
    std::vector<const L *> all;
    for (auto k : {Kind::Gsc, Kind::Menu, Kind::Shader, Kind::Efx, Kind::Map, Kind::Str, Kind::Csv, Kind::Cfg,
                   Kind::KeyValue, Kind::Record, Kind::Export})
        all.push_back(&language(k));
    return all;
}

bool detect(const std::filesystem::path &path, Kind &kind) {
    const std::string ext = lower(path.extension().string());
    static const std::pair<const char *, Kind> table[] = {
        {".gsc", Kind::Gsc},        {".menu", Kind::Menu},         {".arena", Kind::Menu},
        {".shader", Kind::Shader},  {".efx", Kind::Efx},           {".map", Kind::Map},
        {".str", Kind::Str},        {".csv", Kind::Csv},           {".cfg", Kind::Cfg},
        {".atr", Kind::KeyValue},   {".sun", Kind::KeyValue},      {".shock", Kind::KeyValue},
        {".camera", Kind::KeyValue}, {".xmodel_export", Kind::Export}, {".xanim_export", Kind::Export}};
    for (const auto &[e, k] : table)
        if (ext == e) {
            kind = k;
            return true;
        }
    if (ext.empty())
        for (const auto &part : path.parent_path()) {
            const std::string dir = lower(part.string());
            if (dir == "weapons" || dir == "vehicles") {
                kind = Kind::Record;
                return true;
            }
        }
    return false;
}

bool apply(TextEditor &editor, const std::filesystem::path &path) {
    Kind kind;
    if (!detect(path, kind))
        return false;
    editor.SetLanguageDefinition(language(kind));
    return true;
}
} // namespace cod1
