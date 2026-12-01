#pragma once
// Custom frameless Windows 11 Acrylic mini context menu rendered via Direct2D.
// Replaces the legacy Win32 right-click HMENU tree with a crisp 5-item action menu.
#include <windows.h>

#include <string>
#include <vector>

#include "fluent_ui.h"
#include "vector_icons.h"

namespace quick_menu {

struct Item {
    std::wstring label;
    std::wstring badge;
    wchar_t glyph = 0;
    vector_icons::VectorIcon vectorIcon = vector_icons::VectorIcon::None;
    UINT id = 0;
    bool separator = false;
    bool grayed = false;
    bool destructive = false;
};

void Show(HINSTANCE inst, POINT screenPt, bool light, const std::vector<Item>& items, void (*onCommand)(UINT),
          fluent::ThemePreset themePreset = fluent::ThemePreset::GlassDark);
void Close();
bool IsOpen();

}  // namespace quick_menu
