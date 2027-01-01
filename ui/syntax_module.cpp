#include "cod1_syntax.hpp"
#include <sstream>
using L = TextEditor::LanguageDefinition;
using P = TextEditor::PaletteIndex;
static L script(bool py) {
    L l;
    l.mName = py ? "Python" : "C#";
    l.mSingleLineComment = py ? "#" : "//";
    l.mCommentStart = py ? "" : "/*";
    l.mCommentEnd = py ? "" : "*/";
    if (py) l.mPreprocChar = 0;
    std::istringstream words(py ?
        "False None True and as assert async await break class continue def del elif else except finally for from global if import in is lambda nonlocal not or pass raise return try while with yield match case" :
        "abstract as base bool break byte case catch char checked class const continue decimal default delegate do double else enum event explicit extern false finally fixed float for foreach goto if implicit in int interface internal is lock long namespace new null object operator out override params private protected public readonly ref return sbyte sealed short sizeof stackalloc static string struct switch this throw true try typeof uint ulong unchecked unsafe ushort using virtual void volatile while async await var get set init record partial yield where nameof required");
    for(std::string word; words >> word;) l.mKeywords.insert(word);
    l.mTokenRegexStrings = {
        {R"rx(([@$rfbuRFBU]{0,2})"([^"\\]|\\.)*")rx", P::String},
        {R"rx('([^'\\]|\\.)*')rx", py ? P::String : P::CharLiteral},
        {R"(0[xX][a-fA-F0-9_]+|0[bB][01_]+|[0-9][0-9_]*(\.[0-9_]*)?([eE][+-]?[0-9_]+)?)", P::Number},
        {R"([a-zA-Z_][a-zA-Z_0-9]*)", P::Identifier},
        {R"([[:punct:]])", P::Punctuation}};
    return l;
}
// Borrowed descriptors only. The host copies them and keeps the module loaded.
extern "C" __declspec(dllexport) const L *helix_syntax_v1(size_t size, int i) {
    if (size != sizeof(L)) return nullptr;
    static const L python = script(true), cs = script(false);
    switch(i) {
    case 1:return &L::CPlusPlus();
    case 2:return &L::C();
    case 3:return &cs;
    case 4:return &python;
    case 5:return &L::GLSL();
    case 6:return &L::HLSL();
    case 7:return &L::SQL();
    case 8:return &L::Lua();
    default:return i>=9 && i<=19 ? &cod1::language(cod1::Kind(i-9)) : nullptr;
    }
}
extern "C" __declspec(dllexport) int helix_detect_v1(const wchar_t *path) {
    cod1::Kind k{};
    return cod1::detect(path,k) ? 9+int(k) : 0;
}
