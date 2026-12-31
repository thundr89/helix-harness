#pragma once
// "cod1": syntax highlighting for Call of Duty (2003, v1.5) text formats.
// Source: THE DARK BOOK OF COD (https://github.com/thundr89/THE-DARK-BOOK-OF-COD), English
// chapters 01-gsc and 02-formats. Binary formats (.bsp, xmodel/xmodelparts/xmodelsurfs, binary
// xanim) and .pk3 (a renamed zip) cannot be shown in a text editor and are not covered.
#include <TextEditor.h>
#include <filesystem>
#include <vector>

namespace cod1 {
enum class Kind { Gsc, Menu, Shader, Efx, Map, Str, Csv, Cfg, KeyValue, Record, Export };
// Language definition for a format; the reference stays valid for the whole program run.
const TextEditor::LanguageDefinition &language(Kind kind);
// All definitions (used by the smoke test to make sure every regex compiles).
std::vector<const TextEditor::LanguageDefinition *> allLanguages();
// Maps a path to a CoD1 format. Returns false when the file is not a CoD1 format.
bool detect(const std::filesystem::path &path, Kind &kind);
// Applies the matching definition to the editor. Returns false (editor untouched) otherwise.
bool apply(TextEditor &editor, const std::filesystem::path &path);
} // namespace cod1
