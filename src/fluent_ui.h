#pragma once
// Shared Windows 11 Native Fluent design system: semantic tokens, DWM Mica/Acrylic helpers,
// and an anti-aliased Direct2D + DirectWrite surface shared across Quick Menu, Quick Flyout,
// and the Unified Control Center Hub.
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "vector_icons.h"

namespace fluent {

struct Color {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

constexpr Color Rgba(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) {
    return {
        static_cast<float>(r) / 255.0f,
        static_cast<float>(g) / 255.0f,
        static_cast<float>(b) / 255.0f,
        static_cast<float>(a) / 255.0f,
    };
}

inline Color FromColorRef(COLORREF c, float a = 1.0f) {
    return {
        static_cast<float>(c & 0xFFu) / 255.0f,
        static_cast<float>((c >> 8) & 0xFFu) / 255.0f,
        static_cast<float>((c >> 16) & 0xFFu) / 255.0f,
        std::clamp(a, 0.0f, 1.0f),
    };
}

inline Color WithAlpha(Color c, float a) {
    c.a = std::clamp(a, 0.0f, 1.0f);
    return c;
}

inline Color LerpColor(Color a, Color b, float t) {
    const float k = std::clamp(t, 0.0f, 1.0f);
    return {
        a.r + (b.r - a.r) * k,
        a.g + (b.g - a.g) * k,
        a.b + (b.b - a.b) * k,
        a.a + (b.a - a.a) * k,
    };
}

inline Color BlendOver(Color fg, Color bg) {
    const float inv = 1.0f - fg.a;
    return {
        fg.r * fg.a + bg.r * inv,
        fg.g * fg.a + bg.g * inv,
        fg.b * fg.a + bg.b * inv,
        fg.a + bg.a * inv,
    };
}

inline std::uint32_t PackColor(Color c) {
    auto ch = [](float v) -> std::uint32_t {
        return static_cast<std::uint32_t>(std::clamp(static_cast<int>(v * 255.0f + 0.5f), 0, 255));
    };
    return (ch(c.a) << 24) | (ch(c.r) << 16) | (ch(c.g) << 8) | ch(c.b);
}

inline COLORREF ToColorRef(Color c) {
    auto ch = [](float v) -> BYTE {
        return static_cast<BYTE>(std::clamp(static_cast<int>(v * 255.0f + 0.5f), 0, 255));
    };
    return RGB(ch(c.r), ch(c.g), ch(c.b));
}

inline float Luminance(Color c) {
    return 0.2126f * c.r + 0.7152f * c.g + 0.0722f * c.b;
}

struct Rect {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;

    float Width() const { return right - left; }
    float Height() const { return bottom - top; }
    bool Contains(float x, float y) const { return x >= left && x < right && y >= top && y < bottom; }
};

inline Rect FromRECT(const RECT& r) {
    return {
        static_cast<float>(r.left),
        static_cast<float>(r.top),
        static_cast<float>(r.right),
        static_cast<float>(r.bottom),
    };
}

inline RECT ToRECT(const Rect& r) {
    return {
        static_cast<LONG>(std::floor(r.left + 0.5f)),
        static_cast<LONG>(std::floor(r.top + 0.5f)),
        static_cast<LONG>(std::floor(r.right + 0.5f)),
        static_cast<LONG>(std::floor(r.bottom + 0.5f)),
    };
}

enum class FontRole {
    Display26,
    Title18,
    Subtitle15,
    Body13,
    BodyBold13,
    Caption11,
    CaptionBold11,
    Icon16,
    Icon13,
};

enum class Align {
    Left,
    Center,
    Right,
};

enum class Backdrop {
    None,
    Mica,
    MicaAlt,
    Acrylic,
};

enum class ThemePreset : int {
    GlassDark = 0,
    FluentDark = 1,
    FluentLight = 2,
    FluentSystem = 3,
};

inline ThemePreset ClampThemePreset(int v) {
    if (v < 0 || v > 3) return ThemePreset::GlassDark;
    return static_cast<ThemePreset>(v);
}

inline bool ResolveLightTheme(ThemePreset preset, bool systemLight) {
    switch (preset) {
        case ThemePreset::GlassDark:    return false;
        case ThemePreset::FluentDark:   return false;
        case ThemePreset::FluentLight:  return true;
        case ThemePreset::FluentSystem: return systemLight;
    }
    return false;
}

struct Theme {
    bool light = false;
    bool hasBackdrop = false;

    Color canvas;
    Color sidebar;
    Color card;
    Color cardHover;
    Color cardActive;
    Color control;
    Color controlHover;
    Color controlPressed;
    Color border;
    Color borderStrong;
    Color divider;
    Color specular;
    Color text;
    Color textSecondary;
    Color textDisabled;
    Color accent;
    Color onAccent;
    Color green;
    Color amber;
    Color red;
    Color blue;
    Color purple;
    Color chartBg;
    Color scrollbar;
    Color editBg;
};

inline Theme BuildTheme(bool light, bool hasBackdrop, Color accent, ThemePreset preset = ThemePreset::GlassDark) {
    Theme t;
    t.light = light;
    t.hasBackdrop = hasBackdrop;
    t.accent = accent;
    t.onAccent = Luminance(accent) > 0.45f ? Rgba(12, 12, 12) : Rgba(255, 255, 255);

    if (light) {
        t.text = Rgba(27, 27, 27);
        t.textSecondary = Rgba(88, 92, 100);
        t.textDisabled = Rgba(158, 158, 158);
        t.green = Rgba(16, 124, 16);
        t.amber = Rgba(184, 107, 0);
        t.red = Rgba(196, 43, 28);
        t.blue = Rgba(0, 103, 192);
        t.purple = Rgba(123, 75, 206);
        t.scrollbar = Rgba(0, 0, 0, 58);
        t.editBg = Rgba(255, 255, 255);
        t.specular = (preset == ThemePreset::GlassDark) ? Rgba(255, 255, 255, 160) : Rgba(0, 0, 0, 0);
        if (hasBackdrop) {
            t.canvas = Rgba(243, 243, 243, 108);
            t.sidebar = Rgba(243, 243, 243, 82);
            t.card = Rgba(255, 255, 255, 212);
            t.cardHover = Rgba(255, 255, 255, 238);
            t.cardActive = Rgba(255, 255, 255, 248);
            t.control = Rgba(255, 255, 255, 218);
            t.controlHover = Rgba(244, 246, 250, 246);
            t.controlPressed = Rgba(226, 230, 238, 235);
            t.border = Rgba(0, 0, 0, 32);
            t.borderStrong = Rgba(0, 0, 0, 48);
            t.divider = Rgba(0, 0, 0, 20);
            t.chartBg = Rgba(236, 238, 242, 160);
        } else {
            t.canvas = Rgba(243, 243, 243);
            t.sidebar = Rgba(235, 235, 235);
            t.card = Rgba(255, 255, 255);
            t.cardHover = Rgba(247, 247, 247);
            t.cardActive = Rgba(240, 244, 250);
            t.control = Rgba(251, 251, 251);
            t.controlHover = Rgba(240, 240, 240);
            t.controlPressed = Rgba(228, 232, 240);
            t.border = Rgba(210, 214, 222);
            t.borderStrong = Rgba(186, 192, 204);
            t.divider = Rgba(228, 230, 236);
            t.chartBg = Rgba(245, 246, 248);
        }
    } else if (preset == ThemePreset::GlassDark) {
        // Glass Dark palette: cool charcoal glass layers with specular hairline highlight
        t.text = Rgba(245, 247, 252);
        t.textSecondary = Rgba(168, 178, 198);
        t.textDisabled = Rgba(106, 114, 132);
        t.green = Rgba(74, 222, 128);
        t.amber = Rgba(251, 191, 36);
        t.red = Rgba(251, 113, 133);
        t.blue = Rgba(56, 189, 248);
        t.purple = Rgba(192, 132, 252);
        t.scrollbar = Rgba(255, 255, 255, 76);
        t.editBg = Rgba(22, 26, 36);
        t.specular = Rgba(255, 255, 255, 34);
        if (hasBackdrop) {
            t.canvas = Rgba(10, 12, 18, 92);
            t.sidebar = Rgba(14, 17, 25, 148);
            t.card = Rgba(26, 30, 42, 168);
            t.cardHover = Rgba(38, 44, 60, 198);
            t.cardActive = Rgba(46, 54, 74, 218);
            t.control = Rgba(34, 40, 54, 182);
            t.controlHover = Rgba(48, 56, 74, 216);
            t.controlPressed = Rgba(20, 24, 34, 215);
            t.border = Rgba(255, 255, 255, 28);
            t.borderStrong = Rgba(255, 255, 255, 52);
            t.divider = Rgba(255, 255, 255, 20);
            t.chartBg = Rgba(10, 13, 20, 140);
        } else {
            t.canvas = Rgba(15, 17, 23);
            t.sidebar = Rgba(20, 23, 31);
            t.card = Rgba(28, 32, 43);
            t.cardHover = Rgba(38, 43, 56);
            t.cardActive = Rgba(45, 52, 68);
            t.control = Rgba(36, 42, 56);
            t.controlHover = Rgba(48, 55, 72);
            t.controlPressed = Rgba(24, 28, 38);
            t.border = Rgba(52, 58, 74);
            t.borderStrong = Rgba(74, 84, 106);
            t.divider = Rgba(42, 48, 62);
            t.chartBg = Rgba(18, 21, 29);
        }
    } else {
        // Classic neutral Windows 11 Acrylic dark palette
        t.text = Rgba(243, 243, 243);
        t.textSecondary = Rgba(184, 184, 184);
        t.textDisabled = Rgba(118, 118, 118);
        t.green = Rgba(108, 203, 95);
        t.amber = Rgba(255, 185, 0);
        t.red = Rgba(255, 107, 114);
        t.blue = Rgba(96, 205, 255);
        t.purple = Rgba(197, 138, 249);
        t.scrollbar = Rgba(255, 255, 255, 68);
        t.editBg = Rgba(46, 46, 46);
        t.specular = Rgba(0, 0, 0, 0);
        if (hasBackdrop) {
            t.canvas = Rgba(28, 28, 28, 56);
            t.sidebar = Rgba(255, 255, 255, 8);
            t.card = Rgba(44, 44, 44, 175);
            t.cardHover = Rgba(58, 58, 58, 204);
            t.cardActive = Rgba(68, 68, 68, 215);
            t.control = Rgba(52, 52, 52, 196);
            t.controlHover = Rgba(68, 68, 68, 225);
            t.controlPressed = Rgba(36, 36, 36, 215);
            t.border = Rgba(255, 255, 255, 22);
            t.borderStrong = Rgba(255, 255, 255, 36);
            t.divider = Rgba(255, 255, 255, 18);
            t.chartBg = Rgba(18, 18, 18, 110);
        } else {
            t.canvas = Rgba(28, 28, 28);
            t.sidebar = Rgba(32, 32, 32);
            t.card = Rgba(42, 42, 42);
            t.cardHover = Rgba(52, 52, 52);
            t.cardActive = Rgba(58, 58, 58);
            t.control = Rgba(50, 50, 50);
            t.controlHover = Rgba(62, 62, 62);
            t.controlPressed = Rgba(34, 34, 34);
            t.border = Rgba(62, 62, 62);
            t.borderStrong = Rgba(78, 78, 78);
            t.divider = Rgba(54, 54, 54);
            t.chartBg = Rgba(24, 24, 24);
        }
    }
    return t;
}

inline RECT ClampRectToWorkArea(int x, int y, int w, int h, const RECT& work, int margin = 8) {
    const int availW = std::max(1, static_cast<int>(work.right - work.left - 2 * margin));
    const int availH = std::max(1, static_cast<int>(work.bottom - work.top - 2 * margin));
    const int clampedW = std::clamp(w, 1, availW);
    const int clampedH = std::clamp(h, 1, availH);
    const int minX = static_cast<int>(work.left) + margin;
    const int maxX = std::max(minX, static_cast<int>(work.right) - margin - clampedW);
    const int minY = static_cast<int>(work.top) + margin;
    const int maxY = std::max(minY, static_cast<int>(work.bottom) - margin - clampedH);
    const int cx = std::clamp(x, minX, maxX);
    const int cy = std::clamp(y, minY, maxY);
    return { cx, cy, cx + clampedW, cy + clampedH };
}

inline int ScaleDip(int logical, UINT dpi) {
    return MulDiv(logical, dpi ? static_cast<int>(dpi) : 96, 96);
}

inline float ScaleDipF(float logical, UINT dpi) {
    return logical * static_cast<float>(dpi ? dpi : 96u) / 96.0f;
}

inline bool AppsUseLightTheme() {
    DWORD v = 1, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &sz);
    return v != 0;
}

inline Color SystemAccent(bool light) {
    BYTE palette[32] = {};
    DWORD size = sizeof(palette);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &size) == ERROR_SUCCESS &&
        size >= 32) {
        const BYTE* c = palette + (light ? 4 : 1) * 4;
        return Rgba(c[0], c[1], c[2]);
    }
    return light ? Rgba(0, 95, 184) : Rgba(96, 205, 255);
}

struct ChartPoint {
    float x = 0.0f;  // normalized [0..1]
    float y = 0.0f;  // normalized [0..1] (0 bottom, 1 top)
};

struct ChartSegment {
    std::vector<ChartPoint> pts;
    Color color;
};

// Applies dark/light titlebar mode, Windows 11 rounded corners, and DWM backdrop (Mica/MicaAlt/Acrylic).
// Returns true if the translucent DWM backdrop succeeded (caller should use transparent canvas tokens).
bool ApplyBackdrop(HWND hwnd, Backdrop kind, bool light, ThemePreset preset = ThemePreset::GlassDark);

// Releases shared Direct2D / DirectWrite factories on clean shutdown.
void Shutdown();

// Creates a scaled Segoe UI Variable Text font for native child controls such as inline EDIT boxes.
HFONT CreateEditFont(UINT dpi, int logicalPx = 13);

// Reusable Direct2D + DirectWrite backing surface targeting a cached 32-bpp DIB and blitting to PaintDC.
class Surface {
  public:
    Surface();
    ~Surface();
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;

    bool Begin(HDC paintDC, int width, int height, UINT dpi);
    bool End();

    void Clear(Color color);
    void PushClip(const Rect& rect);
    void PopClip();

    void FillRect(const Rect& rect, Color fill);
    void FillRoundRect(const Rect& rect, float radius, Color fill);
    void StrokeRoundRect(const Rect& rect, float radius, Color stroke, float width = 1.0f);
    void DrawCard(const Rect& rect, float radius, const Theme& theme, bool hovered = false, bool active = false,
                  bool strongBorder = false, bool pressed = false);
    void DrawFocusRing(const Rect& rect, float radius, const Theme& theme);

    void DrawText(const std::wstring& text, const Rect& rect, FontRole role, Color color,
                  Align align = Align::Left, bool ellipsis = true, bool wrap = false, bool rtl = false);
    float MeasureTextWidth(const std::wstring& text, FontRole role, UINT dpi = 0);

    void DrawVectorIcon(vector_icons::VectorIcon icon, const Rect& box, float iconSize, Color color);
    void DrawSwitch(const Rect& track, bool on, bool grayed, const Theme& theme);
    void DrawSwitch(const Rect& track, float progress, bool hovered, bool pressed, bool grayed, const Theme& theme);
    void DrawProgressBar(const Rect& rect, float fraction, Color fill, Color track);
    void DrawMiniButton(const Rect& rect, float radius, wchar_t glyph, bool enabled, bool hovered,
                        const Theme& theme, bool pressed = false);
    void DrawPillButton(const Rect& rect, float radius, const std::wstring& label, wchar_t glyph, bool primary,
                        bool hovered, bool enabled, const Theme& theme, bool pressed = false);
    void DrawAreaChart(const Rect& plot, const std::vector<ChartPoint>& pts, Color stroke,
                       float strokeWidth = 1.8f, float topAlpha = 0.24f);
    void DrawChartSegments(const Rect& plot, const std::vector<ChartSegment>& segments,
                           float strokeWidth = 2.0f, float topAlpha = 0.20f);

  private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}  // namespace fluent
