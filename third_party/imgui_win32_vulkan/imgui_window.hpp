#pragma once
#include <windows.h>

// Single-window Win32 + Vulkan backend for an existing Dear ImGui context.
namespace imgui_window {
bool initialize(HWND window);
void resize(int width, int height);
bool handle_message(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
void begin_frame(HWND window);
void present();
void shutdown();
} // namespace imgui_window
