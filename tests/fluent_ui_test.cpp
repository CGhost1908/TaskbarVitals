#include "../src/fluent_ui.h"

#include <cassert>
#include <cstdio>

static void TestColors() {
    using namespace fluent;
    const Color c = Rgba(0x12, 0xAB, 0xEF, 0x80);
    assert(c.r > 0.06f && c.r < 0.08f);
    assert(c.g > 0.66f && c.g < 0.68f);
    assert(c.b > 0.93f && c.b < 0.95f);
    assert(c.a > 0.49f && c.a < 0.51f);

    const COLORREF cr = RGB(0x20, 0x7F, 0xE0);
    const Color conv = FromColorRef(cr, 0.75f);
    const COLORREF back = ToColorRef(conv);
    assert(GetRValue(back) == 0x20);
    assert(GetGValue(back) == 0x7F);
    assert(GetBValue(back) == 0xE0);
    assert((PackColor(Rgba(10, 20, 30, 255)) & 0x00FFFFFFu) == 0x000A141Eu);
}

static void TestThemes() {
    using namespace fluent;
    const Color lightAccent = Rgba(0, 95, 184);
    const Color darkAccent = Rgba(96, 205, 255);

    Theme tDarkGlass = BuildTheme(false, true, darkAccent);
    assert(!tDarkGlass.light && tDarkGlass.hasBackdrop);
    assert(tDarkGlass.canvas.a < 0.5f);
    assert(tDarkGlass.card.a > 0.55f && tDarkGlass.controlPressed.a > 0.7f);
    assert(tDarkGlass.specular.a > 0.05f && tDarkGlass.specular.a < 0.25f);
    assert(Luminance(tDarkGlass.text) > 0.9f);
    assert(Luminance(tDarkGlass.textSecondary) > 0.4f);
    assert(Luminance(tDarkGlass.onAccent) < 0.1f);

    Theme tDarkOpaque = BuildTheme(false, false, darkAccent);
    assert(tDarkOpaque.canvas.a == 1.0f);
    assert(tDarkOpaque.card.a == 1.0f);
    assert(tDarkOpaque.controlPressed.a == 1.0f);

    Theme tLightGlass = BuildTheme(true, true, lightAccent);
    assert(tLightGlass.light && tLightGlass.hasBackdrop);
    assert(tLightGlass.canvas.a < 0.6f);
    assert(tLightGlass.border.a >= 30.0f / 255.0f);
    assert(Luminance(tLightGlass.text) < 0.15f);
    assert(Luminance(tLightGlass.onAccent) > 0.9f);

    Theme tLightOpaque = BuildTheme(true, false, lightAccent);
    assert(tLightOpaque.canvas.a == 1.0f);
    assert(tLightOpaque.card.a == 1.0f);
    assert(tLightOpaque.controlPressed.a == 1.0f);

    assert(ClampThemePreset(-1) == ThemePreset::GlassDark);
    assert(ClampThemePreset(0) == ThemePreset::GlassDark);
    assert(ClampThemePreset(1) == ThemePreset::FluentDark);
    assert(ClampThemePreset(2) == ThemePreset::FluentLight);
    assert(ClampThemePreset(3) == ThemePreset::FluentSystem);
    assert(ClampThemePreset(99) == ThemePreset::GlassDark);

    assert(!ResolveLightTheme(ThemePreset::GlassDark, false));
    assert(!ResolveLightTheme(ThemePreset::GlassDark, true));
    assert(!ResolveLightTheme(ThemePreset::FluentDark, false));
    assert(!ResolveLightTheme(ThemePreset::FluentDark, true));
    assert(ResolveLightTheme(ThemePreset::FluentLight, false));
    assert(ResolveLightTheme(ThemePreset::FluentLight, true));
    assert(!ResolveLightTheme(ThemePreset::FluentSystem, false));
    assert(ResolveLightTheme(ThemePreset::FluentSystem, true));

    Theme tFluentDark = BuildTheme(false, true, darkAccent, ThemePreset::FluentDark);
    assert(!tFluentDark.light && tFluentDark.hasBackdrop);
    assert(tFluentDark.canvas.r == tFluentDark.canvas.g && tFluentDark.canvas.g == tFluentDark.canvas.b);
    assert(tFluentDark.canvas.a < 0.30f);
    assert(tFluentDark.specular.a == 0.0f);
    assert(Luminance(tFluentDark.text) > 0.9f);

    Theme tFluentDarkOpaque = BuildTheme(false, false, darkAccent, ThemePreset::FluentDark);
    assert(tFluentDarkOpaque.canvas.a == 1.0f);
    assert(tFluentDarkOpaque.specular.a == 0.0f);

    Theme tFluentLight = BuildTheme(true, true, lightAccent, ThemePreset::FluentLight);
    assert(tFluentLight.light && tFluentLight.hasBackdrop);
    assert(tFluentLight.specular.a == 0.0f);
    assert(Luminance(tFluentLight.text) < 0.15f);

    const Color lerped = LerpColor(Rgba(0, 0, 0, 255), Rgba(100, 200, 255, 255), 0.5f);
    assert(lerped.r > 0.18f && lerped.r < 0.21f);
    assert(lerped.g > 0.38f && lerped.g < 0.41f);
    assert(lerped.b > 0.49f && lerped.b < 0.51f);
}

static void TestClampWorkArea() {
    RECT work{ 100, 50, 1100, 850 };
    RECT r1 = fluent::ClampRectToWorkArea(1050, 800, 300, 400, work, 10);
    assert(r1.right <= 1090);
    assert(r1.bottom <= 840);
    assert(r1.left == 790);
    assert(r1.top == 440);

    RECT r2 = fluent::ClampRectToWorkArea(0, 0, 2000, 1200, work, 8);
    assert(r2.left == 108);
    assert(r2.top == 58);
    assert(r2.right == 1092);
    assert(r2.bottom == 842);
}

int main() {
    TestColors();
    TestThemes();
    TestClampWorkArea();
    std::printf("Fluent UI tests passed (color packing, light/dark themes, backdrop alpha, work-area clamping).\n");
    return 0;
}
