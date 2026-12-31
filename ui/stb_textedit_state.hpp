#pragma once
// UI-02: the composer context menu enables/disables Undo and Redo by querying
// ImGui's internal stb_textedit undo/redo stacks. ImGui only forward-declares
// ImStb::STB_TexteditState in imgui_internal.h, so include imstb_textedit.h
// here -- inside namespace ImStb and without IMSTB_TEXTEDIT_IMPLEMENTATION,
// mirroring imgui_widgets.cpp -- to complete the type with an identical
// layout: imgui_internal.h defines IMSTB_TEXTEDIT_CHARTYPE as char and the
// undo counts, and POSITIONTYPE falls back to the same int default in both
// translation units. The stb functions themselves stay uncompiled because the
// implementation block is disabled.
#include <imgui_internal.h>
namespace ImStb {
#include <imstb_textedit.h>
}
