#include "quick_menu.h"

#include <windowsx.h>

#include <algorithm>
#include <vector>

#include "fluent_ui.h"
#include "i18n.h"
#include "memory_trim.h"

namespace quick_menu {
namespace {

constexpr wchar_t kClassName[] = L"TaskbarVitalsQuickMenu";
constexpr int kPad = 6;
constexpr int kRowH = 36;
constexpr int kSepH = 9;
constexpr int kMinW = 236;
constexpr int kMaxW = 292;

HWND g_hwnd = nullptr;
bool g_light = false;
fluent::ThemePreset g_preset = fluent::ThemePreset::GlassDark;
bool g_hasBackdrop = false;
UINT g_dpi = 96;
std::vector<Item> g_items;
std::vector<RECT> g_itemRects;
int g_hover = -1;
int g_pressed = -1;
bool g_trackingLeave = false;
void (*g_onCommand)(UINT) = nullptr;
fluent::Surface g_surface;

int S(int v) { return fluent::ScaleDip(v, g_dpi); }
float SF(float v) { return fluent::ScaleDipF(v, g_dpi); }

bool IsSelectable(int idx) {
    return idx >= 0 && idx < static_cast<int>(g_items.size()) &&
           !g_items[idx].separator && !g_items[idx].grayed && g_items[idx].id != 0;
}

int MeasureWidth() {
    const float dpiScale = std::max(1.0f, static_cast<float>(g_dpi) / 96.0f);
    float widest = static_cast<float>(kMinW);
    for (const auto& it : g_items) {
        if (it.separator) continue;
        float lw = g_surface.MeasureTextWidth(it.label, fluent::FontRole::Body13, g_dpi);
        if (lw <= 0.0f) lw = static_cast<float>(it.label.size()) * 7.5f;
        else lw /= dpiScale;

        float bw = 0.0f;
        if (!it.badge.empty()) {
            bw = g_surface.MeasureTextWidth(it.badge, fluent::FontRole::Caption11, g_dpi);
            bw = (bw > 0.0f ? bw / dpiScale : static_cast<float>(it.badge.size()) * 6.5f) + 18.0f;
        }
        widest = std::max(widest, 16.0f + 24.0f + lw + bw + 28.0f);
    }
    return S(std::clamp(static_cast<int>(widest + 0.5f), kMinW, kMaxW));
}

int ComputeLayout(int clientW) {
    g_itemRects.assign(g_items.size(), RECT{});
    int y = S(kPad);
    const int left = S(kPad);
    const int right = std::max(left + 1, clientW - S(kPad));
    for (size_t i = 0; i < g_items.size(); ++i) {
        const int h = g_items[i].separator ? S(kSepH) : S(kRowH);
        g_itemRects[i] = { left, y, right, y + h };
        y += h;
    }
    return y + S(kPad);
}

int HitTest(POINT pt) {
    for (size_t i = 0; i < g_itemRects.size(); ++i) {
        if (PtInRect(&g_itemRects[i], pt)) {
            return IsSelectable(static_cast<int>(i)) ? static_cast<int>(i) : -1;
        }
    }
    return -1;
}

void ActivateItem(int idx) {
    if (!IsSelectable(idx)) return;
    const UINT cmd = g_items[idx].id;
    auto cb = g_onCommand;
    if (g_hwnd) DestroyWindow(g_hwnd);
    if (cb && cmd) cb(cmd);
}

void Paint(HDC dc, int width, int height) {
    if (!g_surface.Begin(dc, width, height, g_dpi)) return;
    const fluent::Theme t = fluent::BuildTheme(g_light, g_hasBackdrop, fluent::SystemAccent(g_light), g_preset);
    g_surface.Clear(t.canvas);

    if (!g_hasBackdrop) {
        g_surface.StrokeRoundRect({ 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height) },
                                  SF(8.0f), t.borderStrong, 1.0f);
    }

    const bool rtl = i18n::Rtl();
    for (size_t i = 0; i < g_items.size() && i < g_itemRects.size(); ++i) {
        const Item& it = g_items[i];
        const fluent::Rect r = fluent::FromRECT(g_itemRects[i]);
        if (it.separator) {
            const float cy = std::floor((r.top + r.bottom) * 0.5f);
            g_surface.FillRect({ r.left + SF(10), cy, r.right - SF(10), cy + 1.0f }, t.divider);
            continue;
        }

        const bool hov = (static_cast<int>(i) == g_hover) && !it.grayed;
        const bool pressed = (static_cast<int>(i) == g_pressed) && !it.grayed;
        const bool activeDanger = it.destructive && (hov || pressed);
        const fluent::Rect drawRc = pressed
            ? fluent::Rect{ r.left + 1.0f, r.top + 1.0f, r.right - 1.0f, r.bottom - 1.0f }
            : r;
        if (pressed) {
            const fluent::Color pressFill = it.destructive ? fluent::WithAlpha(t.red, 0.24f) : t.controlPressed;
            g_surface.FillRoundRect(drawRc, SF(6.0f), pressFill);
        } else if (hov) {
            const fluent::Color hovFill = it.destructive ? fluent::WithAlpha(t.red, 0.16f) : t.cardHover;
            g_surface.FillRoundRect(drawRc, SF(6.0f), hovFill);
        }

        const fluent::Color fg = it.grayed ? t.textDisabled
                               : activeDanger ? t.red
                                              : t.text;
        const fluent::Color icCol = it.grayed ? t.textDisabled
                                  : activeDanger ? t.red
                                                 : t.textSecondary;

        const float padX = SF(10.0f);
        const float iconBox = SF(18.0f);
        const fluent::Rect iconRc = rtl
            ? fluent::Rect{ drawRc.right - padX - iconBox, drawRc.top, drawRc.right - padX, drawRc.bottom }
            : fluent::Rect{ drawRc.left + padX, drawRc.top, drawRc.left + padX + iconBox, drawRc.bottom };

        if (it.vectorIcon != vector_icons::VectorIcon::None) {
            g_surface.DrawVectorIcon(it.vectorIcon, iconRc, SF(14.0f), icCol);
        } else if (it.glyph != 0) {
            g_surface.DrawText(std::wstring(1, it.glyph), iconRc, fluent::FontRole::Icon13, icCol,
                               fluent::Align::Center, false, false, false);
        }

        float textStart = rtl ? drawRc.left + padX : iconRc.right + SF(10.0f);
        float textEnd = rtl ? iconRc.left - SF(10.0f) : drawRc.right - padX;
        if (!it.badge.empty()) {
            const float bw = std::min<float>(SF(90.0f), g_surface.MeasureTextWidth(it.badge, fluent::FontRole::Caption11, g_dpi) + SF(14.0f));
            const float bh = SF(20.0f);
            const float by = (drawRc.top + drawRc.bottom - bh) * 0.5f;
            const fluent::Rect brc = rtl
                ? fluent::Rect{ textStart, by, textStart + bw, by + bh }
                : fluent::Rect{ textEnd - bw, by, textEnd, by + bh };
            g_surface.FillRoundRect(brc, SF(5.0f), t.control);
            g_surface.DrawText(it.badge, brc, fluent::FontRole::Caption11, t.textSecondary,
                               fluent::Align::Center, true, false, rtl);
            if (rtl) textStart = brc.right + SF(8.0f);
            else textEnd = brc.left - SF(8.0f);
        }

        g_surface.DrawText(it.label, { textStart, drawRc.top, std::max(textStart + 4.0f, textEnd), drawRc.bottom },
                           fluent::FontRole::Body13, fg, fluent::Align::Left, true, false, rtl);
    }

    g_surface.End();
}

LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_NCCALCSIZE:
            if (wp == TRUE) return 0;
            break;
        case WM_NCHITTEST:
            return HTCLIENT;
        case WM_CREATE:
            g_hwnd = h;
            g_dpi = GetDpiForWindow(h);
            g_hasBackdrop = fluent::ApplyBackdrop(h, fluent::Backdrop::Acrylic, g_light, g_preset);
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                DestroyWindow(h);
                return 0;
            }
            break;
        case WM_MOUSEMOVE: {
            if (!g_trackingLeave) {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, h, 0 };
                TrackMouseEvent(&tme);
                g_trackingLeave = true;
            }
            const int hit = HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
            if (hit != g_hover) {
                g_hover = hit;
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(h, &pt);
                SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(HitTest(pt) >= 0 ? IDC_HAND : IDC_ARROW)));
                return TRUE;
            }
            break;
        case WM_MOUSELEAVE:
            g_trackingLeave = false;
            if (g_hover != -1) {
                g_hover = -1;
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN:
            g_pressed = HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
            if (g_pressed >= 0) SetCapture(h);
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        case WM_LBUTTONUP: {
            const int hit = HitTest({ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) });
            const int wasPressed = g_pressed;
            g_pressed = -1;
            if (GetCapture() == h) ReleaseCapture();
            if (wasPressed >= 0 && hit == wasPressed) ActivateItem(hit);
            else InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (g_pressed != -1) {
                g_pressed = -1;
                InvalidateRect(h, nullptr, FALSE);
            }
            return 0;
        case WM_KEYDOWN: {
            if (wp == VK_ESCAPE) {
                DestroyWindow(h);
                return 0;
            }
            if ((wp == VK_RETURN || wp == VK_SPACE) && IsSelectable(g_hover)) {
                ActivateItem(g_hover);
                return 0;
            }
            if (wp == VK_DOWN || wp == VK_UP) {
                const int n = static_cast<int>(g_items.size());
                if (n > 0) {
                    const int step = (wp == VK_DOWN) ? 1 : -1;
                    int idx = (g_hover == -1) ? (step > 0 ? -1 : n) : g_hover;
                    for (int k = 0; k < n; ++k) {
                        idx = (idx + step + n) % n;
                        if (IsSelectable(idx)) {
                            g_hover = idx;
                            InvalidateRect(h, nullptr, FALSE);
                            break;
                        }
                    }
                }
                return 0;
            }
            break;
        }
        case WM_SETTINGCHANGE:
            if (lp && !lstrcmpW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet")) {
                g_hasBackdrop = fluent::ApplyBackdrop(h, fluent::Backdrop::Acrylic, g_light, g_preset);
                InvalidateRect(h, nullptr, FALSE);
            }
            break;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(h, &ps);
            RECT rc{};
            GetClientRect(h, &rc);
            Paint(dc, rc.right - rc.left, rc.bottom - rc.top);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_DESTROY:
            g_hwnd = nullptr;
            g_hover = -1;
            g_pressed = -1;
            g_trackingLeave = false;
            g_items.clear();
            g_itemRects.clear();
            g_onCommand = nullptr;
            memory_trim::Soon();
            return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

}  // namespace

void Show(HINSTANCE inst, POINT screenPt, bool light, const std::vector<Item>& items, void (*onCommand)(UINT),
          fluent::ThemePreset themePreset) {
    if (g_hwnd) DestroyWindow(g_hwnd);
    if (items.empty()) return;

    g_preset = themePreset;
    g_light = fluent::ResolveLightTheme(themePreset, light);
    g_items = items;
    g_onCommand = onCommand;
    g_hover = -1;
    g_pressed = -1;
    g_trackingLeave = false;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;

    // Create briefly at cursor so GetDpiForWindow reflects the target monitor's DPI before final sizing.
    HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClassName, L"",
                             WS_POPUP | WS_THICKFRAME, screenPt.x, screenPt.y, 240, 180,
                             nullptr, nullptr, inst, nullptr);
    if (!h) return;

    g_dpi = GetDpiForWindow(h);
    if (!g_dpi) g_dpi = 96;
    const int winW = MeasureWidth();
    const int winH = ComputeLayout(winW);

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(screenPt, MONITOR_DEFAULTTONEAREST), &mi);
    int x = i18n::Rtl() ? (screenPt.x - winW) : screenPt.x;
    int y = screenPt.y;
    if (y + winH > mi.rcWork.bottom - S(8)) y = screenPt.y - winH;
    const RECT clamped = fluent::ClampRectToWorkArea(x, y, winW, winH, mi.rcWork, S(8));
    SetWindowPos(h, HWND_TOPMOST, clamped.left, clamped.top,
                 clamped.right - clamped.left, clamped.bottom - clamped.top, SWP_SHOWWINDOW);
    SetForegroundWindow(h);
    InvalidateRect(h, nullptr, FALSE);
}

void Close() {
    if (g_hwnd) DestroyWindow(g_hwnd);
}

bool IsOpen() {
    return g_hwnd && IsWindow(g_hwnd);
}

}  // namespace quick_menu
