#include "dashboard.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <string>
#include <unordered_map>
#include <vector>

#include "alert_rules.h"
#include "app_version.h"
#include "battery_history.h"
#include "battery_intelligence.h"
#include "brands.h"
#include "device_aliases.h"
#include "fluent_ui.h"
#include "i18n.h"
#include "memory_trim.h"
#include "vector_icons.h"

namespace dashboard {
namespace {

constexpr wchar_t kDashboardClass[] = L"TaskbarVitalsDashboardWindow";
constexpr int kSidebarW = 228;
constexpr int kPad = 22;
constexpr int kEditId = 9101;
constexpr UINT MSG_EDIT_SUBMIT = WM_APP + 30;
constexpr UINT MSG_EDIT_CANCEL = WM_APP + 31;
constexpr UINT_PTR kAnimTimerId = 41;
constexpr ULONGLONG kTabAnimMs = 160;
constexpr ULONGLONG kSwitchAnimMs = 140;

enum class ZoneKind {
    None,
    NavTab,
    SidebarRefresh,
    OverviewVital,
    OverviewDevice,
    DevicePill,
    DeviceSubTab,
    VitalsSubTab,
    SettingsSubTab,
    HistDays,
    ExportCsv,
    ClearHistory,
    SpeedTest,
    CleanRam,
    SettingsUp,
    SettingsDown,
    SettingsMore,
    SettingsSwitch,
    SettingsSegLeft,
    SettingsSegRight,
    SettingsRow,
    BreadcrumbStep,
    SubBack,
    SubSubmit,
    SubReset,
    SubItem,
};

struct ZoneId {
    ZoneKind kind = ZoneKind::None;
    int idx = 0;
    UINT cmd = 0;
    bool operator==(const ZoneId& o) const { return kind == o.kind && idx == o.idx && cmd == o.cmd; }
    bool operator!=(const ZoneId& o) const { return !(*this == o); }
    bool valid() const { return kind != ZoneKind::None; }
};

struct HitZone {
    RECT rc{};
    ZoneKind kind = ZoneKind::None;
    int idx = 0;
    UINT cmd = 0;
    bool sidebar = false;
    ZoneId Id() const { return { kind, idx, cmd }; }
};

struct SubpageFrame {
    UINT popupId = 0;
    panel::SubpageModel model;
    std::wstring errorText;
};

struct SwitchAnim {
    bool target = false;
    float startVal = 0.0f;
    ULONGLONG startTick = 0;
    bool active = false;
};

struct ChartScreenPt {
    float sx = 0.0f;
    float sy = 0.0f;
    int percent = 0;
    int64_t timestamp = 0;
    bool charging = false;
};

HWND g_dashWnd = nullptr;
HWND g_editHwnd = nullptr;
WNDPROC g_origEditProc = nullptr;
HFONT g_editFont = nullptr;
HBRUSH g_editBrush = nullptr;
COLORREF g_editBrushCol = CLR_INVALID;
bool g_editFocused = false;
RECT g_editBoxRc{};
bool g_editVisible = false;

fluent::Surface g_surface;
bool g_light = false;
bool g_hasBackdrop = false;
UINT g_dpi = 96;

int g_selectedTab = kTabOverview;
int g_deviceSubTab = 0;   // 0: Details & Chart, 1: Comparison, 2: Charging History, 3: Manage & Order
int g_vitalsSubTab = 0;   // 0: Live Monitor, 1: Taskbar & Options
int g_settingsSubTab = 0; // 0: Alerts, 1: Tracking & Polling, 2: General
int g_histDays = 7;
int g_selectedDeviceIndex = 0;
int g_scrollY[5]{};
int g_contentH[5]{};
int g_subScrollY = 0;
int g_subContentH = 0;

std::vector<DeviceStatus> g_devices;
battery_history::Store g_store;
VitalsSnapshot g_vitals;
HubHost g_host;
panel::Model g_settings;
bool g_settingsLoaded = false;
void (*g_speedTestHandler)() = nullptr;

std::vector<SubpageFrame> g_subStack;
std::vector<HitZone> g_zones;
ZoneId g_hoverId{};
ZoneId g_pressedId{};
ZoneId g_focusId{};
bool g_kbFocusVisible = false;
bool g_trackingLeave = false;

std::unordered_map<UINT, SwitchAnim> g_switchAnims;
float g_navTabPos = 0.0f;
float g_navFromTab = 0.0f;
float g_navTargetTab = 0.0f;
ULONGLONG g_navStartTick = 0;
bool g_navAnimInit = false;
bool g_navAnimActive = false;

RECT g_chartPlotRc{};
std::vector<ChartScreenPt> g_chartScreenPts;
bool g_chartHovering = false;
POINT g_chartMousePt{};

RECT g_sbTrackRc{};
RECT g_sbThumbRc{};
bool g_sbVisible = false;
bool g_sbHover = false;
bool g_sbDragging = false;
int g_sbDragOffsetY = 0;
int g_sbContentH = 0;
int g_sbViewportH = 0;

constexpr wchar_t kDashboardRegKey[] = L"Software\\WirelessBattery";
RECT g_lastNormalRect{};
bool g_hasLastNormalRect = false;

int S(int v) { return fluent::ScaleDip(v, g_dpi); }
float SF(float v) { return fluent::ScaleDipF(v, g_dpi); }
bool InSubpage() { return !g_subStack.empty(); }

fluent::ThemePreset CurrentPreset() {
    return g_host.uiTheme ? g_host.uiTheme() : fluent::ThemePreset::GlassDark;
}

bool CurrentLight() {
    const bool sysLight = g_host.light ? g_host.light() : fluent::AppsUseLightTheme();
    return fluent::ResolveLightTheme(CurrentPreset(), sysLight);
}

bool AnimationsEnabled() {
    BOOL en = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &en, 0);
    return en != FALSE;
}

float EaseOutCubic(float t) {
    const float inv = 1.0f - std::clamp(t, 0.0f, 1.0f);
    return 1.0f - inv * inv * inv;
}

void EnsureAnimTimer() {
    if (g_dashWnd && IsWindow(g_dashWnd)) SetTimer(g_dashWnd, kAnimTimerId, 16, nullptr);
}

void StartNavAnimation(int toTab) {
    const float target = static_cast<float>(std::clamp(toTab, 0, 4));
    if (!g_navAnimInit || !AnimationsEnabled()) {
        g_navFromTab = g_navTabPos = g_navTargetTab = target;
        g_navAnimInit = true;
        g_navAnimActive = false;
        return;
    }
    if (std::abs(g_navTargetTab - target) < 0.01f && !g_navAnimActive) return;
    g_navFromTab = g_navTabPos;
    g_navTargetTab = target;
    g_navStartTick = GetTickCount64();
    g_navAnimActive = true;
    EnsureAnimTimer();
}

float SwitchProgress(UINT id, bool on) {
    const float targetVal = on ? 1.0f : 0.0f;
    if (!id) return targetVal;
    const ULONGLONG now = GetTickCount64();
    auto it = g_switchAnims.find(id);
    if (it == g_switchAnims.end()) {
        g_switchAnims.emplace(id, SwitchAnim{ on, targetVal, 0, false });
        return targetVal;
    }
    SwitchAnim& a = it->second;
    auto evalAt = [&](ULONGLONG tNow) -> float {
        if (!a.active) return a.target ? 1.0f : 0.0f;
        const float u = static_cast<float>(tNow - a.startTick) / static_cast<float>(kSwitchAnimMs);
        if (u >= 1.0f) return a.target ? 1.0f : 0.0f;
        const float endV = a.target ? 1.0f : 0.0f;
        return a.startVal + (endV - a.startVal) * EaseOutCubic(u);
    };
    if (a.target != on) {
        const float cur = evalAt(now);
        a.target = on;
        a.startVal = cur;
        a.startTick = now;
        a.active = AnimationsEnabled();
        if (a.active) EnsureAnimTimer();
    }
    const float res = evalAt(now);
    if (a.active && now - a.startTick >= kSwitchAnimMs) a.active = false;
    return res;
}

bool StepAnimations() {
    const ULONGLONG now = GetTickCount64();
    bool any = false;
    if (g_navAnimActive) {
        const float u = static_cast<float>(now - g_navStartTick) / static_cast<float>(kTabAnimMs);
        if (u >= 1.0f) {
            g_navTabPos = g_navTargetTab;
            g_navAnimActive = false;
        } else {
            g_navTabPos = g_navFromTab + (g_navTargetTab - g_navFromTab) * EaseOutCubic(u);
            any = true;
        }
    }
    for (auto& kv : g_switchAnims) {
        if (!kv.second.active) continue;
        if (now - kv.second.startTick >= kSwitchAnimMs) kv.second.active = false;
        else any = true;
    }
    return any;
}

int FindZoneIndex(const ZoneId& id) {
    if (!id.valid()) return -1;
    for (int i = 0; i < static_cast<int>(g_zones.size()); ++i) {
        if (g_zones[i].Id() == id) return i;
    }
    return -1;
}

bool IsZoneHovered(ZoneKind k, int idx = 0, UINT cmd = 0) {
    return g_hoverId == ZoneId{ k, idx, cmd };
}

bool IsZonePressed(ZoneKind k, int idx = 0, UINT cmd = 0) {
    const ZoneId id{ k, idx, cmd };
    return g_pressedId == id && g_hoverId == id;
}

std::wstring RootTabTitle(int tab) {
    switch (tab) {
        case kTabOverview:   return T(L"Overview");
        case kTabDevices:    return T(L"Devices & History");
        case kTabVitals:     return T(L"System Vitals");
        case kTabAppearance: return T(L"Appearance");
        case kTabSettings:   return T(L"Settings");
        default:             return T(L"Control Center");
    }
}

void ReloadSettingsModel() {
    if (!g_host.buildSettings) {
        g_settingsLoaded = false;
        return;
    }
    g_settings = panel::Model{};
    g_host.buildSettings(g_settings);
    g_settingsLoaded = true;
    if (InSubpage() && g_host.buildSubpage) {
        panel::SubpageModel refreshed;
        if (g_host.buildSubpage(g_subStack.back().popupId, refreshed)) {
            g_subStack.back().model = std::move(refreshed);
        } else {
            g_subStack.pop_back();
        }
    }
}

void AddZone(const fluent::Rect& raw, const RECT& clip, ZoneKind k, int idx = 0, UINT cmd = 0, bool sidebar = false) {
    const RECT r = fluent::ToRECT(raw);
    RECT clipped{};
    if (IntersectRect(&clipped, &r, &clip) && clipped.right > clipped.left && clipped.bottom > clipped.top) {
        g_zones.push_back({ clipped, k, idx, cmd, sidebar });
    }
}

void UpdateEditFontAndBrush(const fluent::Theme& t) {
    if (g_editFont) {
        DeleteObject(g_editFont);
        g_editFont = nullptr;
    }
    if (g_editHwnd) {
        g_editFont = fluent::CreateEditFont(g_dpi, 13);
        if (g_editFont) SendMessageW(g_editHwnd, WM_SETFONT, reinterpret_cast<WPARAM>(g_editFont), TRUE);
    }
    const COLORREF col = fluent::ToColorRef(t.editBg);
    if (g_editBrush && g_editBrushCol != col) {
        DeleteObject(g_editBrush);
        g_editBrush = nullptr;
    }
    if (!g_editBrush) {
        g_editBrush = CreateSolidBrush(col);
        g_editBrushCol = col;
    }
}

void ApplyWindowIcons(HWND w, bool lightCaption) {
    if (!w) return;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    const bool lightTaskbar = g_host.light ? g_host.light() : lightCaption;
    auto loadSharedIcon = [&](bool lightSurface, int cxMetric, int cyMetric) -> LPARAM {
        return reinterpret_cast<LPARAM>(LoadImageW(
            inst, MAKEINTRESOURCEW(lightSurface ? 2 : 1), IMAGE_ICON,
            GetSystemMetrics(cxMetric), GetSystemMetrics(cyMetric), LR_SHARED));
    };
    SendMessageW(w, WM_SETICON, ICON_SMALL, loadSharedIcon(lightCaption, SM_CXSMICON, SM_CYSMICON));
    SendMessageW(w, WM_SETICON, ICON_BIG, loadSharedIcon(lightTaskbar, SM_CXICON, SM_CYICON));
}

void ApplyCurrentTheme(HWND w, bool frameChanged) {
    if (!w || !IsWindow(w)) return;
    const fluent::ThemePreset preset = CurrentPreset();
    const bool light = CurrentLight();
    g_light = light;
    g_hasBackdrop = fluent::ApplyBackdrop(w, fluent::Backdrop::Acrylic, light, preset);
    ApplyWindowIcons(w, light);
    UpdateEditFontAndBrush(fluent::BuildTheme(light, g_hasBackdrop, fluent::SystemAccent(light), preset));
    if (frameChanged) {
        SetWindowPos(w, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    InvalidateRect(w, nullptr, FALSE);
}

void CaptureNormalRect(HWND w) {
    if (!w || !IsWindow(w) || IsIconic(w) || IsZoomed(w)) return;
    RECT rc{};
    if (GetWindowRect(w, &rc) && (rc.right - rc.left) >= 400 && (rc.bottom - rc.top) >= 300) {
        g_lastNormalRect = rc;
        g_hasLastNormalRect = true;
    }
}

void SaveWindowPlacementToReg(HWND w) {
    if (!w || !IsWindow(w)) return;
    CaptureNormalRect(w);
    if (g_hasLastNormalRect && (g_lastNormalRect.right - g_lastNormalRect.left) >= 400 &&
        (g_lastNormalRect.bottom - g_lastNormalRect.top) >= 300) {
        RegSetKeyValueW(HKEY_CURRENT_USER, kDashboardRegKey, L"DashboardRect", REG_BINARY,
                        &g_lastNormalRect, sizeof(g_lastNormalRect));
    }
    const DWORD maximized = IsZoomed(w) ? 1u : 0u;
    RegSetKeyValueW(HKEY_CURRENT_USER, kDashboardRegKey, L"DashboardMaximized", REG_DWORD,
                    &maximized, sizeof(maximized));
}

bool LoadWindowPlacementFromReg(RECT& outRect, bool& outMax) {
    outMax = false;
    RECT rc{};
    DWORD sz = sizeof(rc);
    if (RegGetValueW(HKEY_CURRENT_USER, kDashboardRegKey, L"DashboardRect", RRF_RT_REG_BINARY,
                     nullptr, &rc, &sz) != ERROR_SUCCESS || sz != sizeof(rc)) {
        return false;
    }
    if ((rc.right - rc.left) < 400 || (rc.bottom - rc.top) < 300) return false;
    DWORD maxVal = 0, maxSz = sizeof(maxVal);
    if (RegGetValueW(HKEY_CURRENT_USER, kDashboardRegKey, L"DashboardMaximized", RRF_RT_REG_DWORD,
                     nullptr, &maxVal, &maxSz) == ERROR_SUCCESS) {
        outMax = (maxVal != 0);
    }
    outRect = rc;
    return true;
}

void ApplyScrollbarDrag(HWND w, int mouseY) {
    if (!g_sbVisible || g_sbContentH <= g_sbViewportH) return;
    const int trackTop = S(8);
    const int trackH = std::max(12, g_sbViewportH - S(16));
    const int thumbH = std::max(S(32), static_cast<int>(std::lround(
        static_cast<double>(trackH) * static_cast<double>(g_sbViewportH) / static_cast<double>(g_sbContentH))));
    const int travel = std::max(1, trackH - thumbH);
    const int maxScroll = std::max(0, g_sbContentH - g_sbViewportH);
    const int thumbTop = std::clamp(mouseY - g_sbDragOffsetY, trackTop, trackTop + travel);
    const int nextScroll = static_cast<int>(std::lround(
        static_cast<double>(thumbTop - trackTop) * static_cast<double>(maxScroll) / static_cast<double>(travel)));
    if (InSubpage()) g_subScrollY = std::clamp(nextScroll, 0, maxScroll);
    else g_scrollY[g_selectedTab] = std::clamp(nextScroll, 0, maxScroll);
    InvalidateRect(w, nullptr, FALSE);
}

LRESULT CALLBACK EditSubclassProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_KEYDOWN) {
        if (wp == VK_RETURN) {
            if (g_dashWnd) PostMessageW(g_dashWnd, MSG_EDIT_SUBMIT, 0, 0);
            return 0;
        }
        if (wp == VK_ESCAPE) {
            if (g_dashWnd) PostMessageW(g_dashWnd, MSG_EDIT_CANCEL, 0, 0);
            return 0;
        }
        if (wp == VK_TAB && g_dashWnd) {
            SetFocus(g_dashWnd);
            PostMessageW(g_dashWnd, WM_KEYDOWN, VK_TAB, lp);
            return 0;
        }
    } else if (msg == WM_CHAR && (wp == L'\r' || wp == L'\n' || wp == L'\t')) {
        return 0;
    }
    return g_origEditProc ? CallWindowProcW(g_origEditProc, h, msg, wp, lp) : DefWindowProcW(h, msg, wp, lp);
}

void SyncEditControl(bool forceResetText) {
    if (!g_dashWnd) return;
    const bool wantInput = InSubpage() && g_subStack.back().model.input.present;
    if (!wantInput) {
        if (g_editHwnd) ShowWindow(g_editHwnd, SW_HIDE);
        g_editFocused = false;
        return;
    }
    const auto& spec = g_subStack.back().model.input;
    if (!g_editHwnd) {
        g_editHwnd = CreateWindowExW(0, L"EDIT", spec.initial.c_str(),
                                     WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
                                     0, 0, 10, 10, g_dashWnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kEditId)),
                                     GetModuleHandleW(nullptr), nullptr);
        if (g_editHwnd) {
            g_origEditProc = reinterpret_cast<WNDPROC>(
                SetWindowLongPtrW(g_editHwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(EditSubclassProc)));
            if (!g_editFont) g_editFont = fluent::CreateEditFont(g_dpi, 13);
            if (g_editFont) SendMessageW(g_editHwnd, WM_SETFONT, reinterpret_cast<WPARAM>(g_editFont), TRUE);
            SendMessageW(g_editHwnd, EM_SETLIMITTEXT, std::max(1, spec.maxChars), 0);
        }
    }
    if (!g_editHwnd) return;
    if (forceResetText) {
        SendMessageW(g_editHwnd, EM_SETLIMITTEXT, std::max(1, spec.maxChars), 0);
        SetWindowTextW(g_editHwnd, spec.initial.c_str());
    }
    if (g_editVisible && g_editBoxRc.right > g_editBoxRc.left + S(16)) {
        const int insetX = S(12);
        const int editH = S(20);
        const int ey = (g_editBoxRc.top + g_editBoxRc.bottom - editH) / 2;
        MoveWindow(g_editHwnd, g_editBoxRc.left + insetX, ey,
                   std::max(8, static_cast<int>(g_editBoxRc.right - g_editBoxRc.left - 2 * insetX)), editH, TRUE);
        ShowWindow(g_editHwnd, SW_SHOW);
        if (forceResetText) {
            SetFocus(g_editHwnd);
            SendMessageW(g_editHwnd, EM_SETSEL, 0, -1);
        }
    } else {
        ShowWindow(g_editHwnd, SW_HIDE);
    }
}

std::wstring KindToString(DeviceKind k) {
    switch (k) {
        case DeviceKind::Mouse: return T(L"Mouse");
        case DeviceKind::Headset: return T(L"Headset");
        case DeviceKind::Keyboard: return T(L"Keyboard");
        case DeviceKind::Gamepad: return T(L"Gamepad");
        case DeviceKind::Phone: return T(L"Phone");
        case DeviceKind::Microphone: return T(L"Microphone");
        case DeviceKind::Speaker: return T(L"Speaker");
        default: return T(L"Device");
    }
}

void DeviceStatusBadge(const DeviceStatus& d, const fluent::Theme& t, std::wstring& outText,
                       fluent::Color& outColor, wchar_t& outGlyph) {
    outGlyph = 0;
    if (!d.connected) {
        outText = T(L"Disconnected");
        outColor = t.textSecondary;
    } else if (d.full || (d.charging && d.percent >= 100)) {
        outText = T(L"Fully charged");
        outGlyph = 0xE73E;
        outColor = t.green;
    } else if (d.charging) {
        outText = T(L"Charging");
        outGlyph = 0xE945;
        outColor = t.blue;
    } else if (d.asleep) {
        outText = T(L"Sleeping");
        outColor = t.amber;
    } else if (d.percent >= 0 && d.percent <= 20) {
        outText = T(L"Low battery");
        outColor = t.red;
    } else if (d.percent >= 0) {
        outText = T(L"Connected");
        outColor = t.green;
    } else {
        outText = T(L"Reading unavailable");
        outColor = t.textSecondary;
    }
}

fluent::Color DeviceBrandColor(const DeviceStatus& d, const fluent::Theme& t) {
    const Accent acc = BrandOf(d);
    if (acc == Accent::None) return t.accent;
    const BrandColor bc = AccentColor(acc, t.light);
    return fluent::Rgba(bc.r, bc.g, bc.b);
}

std::vector<fluent::ChartPoint> SamplesToChartPoints(const std::vector<battery_history::Sample>& samples) {
    std::vector<fluent::ChartPoint> pts;
    if (samples.size() < 2) return pts;
    pts.reserve(samples.size());
    for (size_t i = 0; i < samples.size(); ++i) {
        pts.push_back({
            static_cast<float>(i) / static_cast<float>(samples.size() - 1),
            static_cast<float>(std::clamp(samples[i].percent, 0, 100)) / 100.0f,
        });
    }
    return pts;
}

std::vector<fluent::ChartPoint> IntSeriesToChartPoints(const std::vector<int>& vals, int maxVal) {
    std::vector<fluent::ChartPoint> pts;
    if (vals.size() < 2 || maxVal <= 0) return pts;
    pts.reserve(vals.size());
    for (size_t i = 0; i < vals.size(); ++i) {
        pts.push_back({
            static_cast<float>(i) / static_cast<float>(vals.size() - 1),
            static_cast<float>(std::clamp(vals[i], 0, maxVal)) / static_cast<float>(maxVal),
        });
    }
    return pts;
}

void PaintSidebar(const fluent::Theme& t, int height) {
    const int sw = S(kSidebarW);
    const RECT sClip{ 0, 0, sw, height };
    g_surface.FillRect({ 0.0f, 0.0f, static_cast<float>(sw), static_cast<float>(height) }, t.sidebar);
    g_surface.FillRect({ static_cast<float>(sw - 1), 0.0f, static_cast<float>(sw), static_cast<float>(height) }, t.divider);

    const bool rtl = i18n::Rtl();
    // Compact Glass Dark identity header (titlebar already carries "Taskbar Vitals")
    const fluent::Rect logoRc{ SF(16), SF(16), SF(52), SF(52) };
    g_surface.FillRoundRect(logoRc, SF(10.0f), fluent::WithAlpha(t.accent, 0.18f));
    g_surface.StrokeRoundRect(logoRc, SF(10.0f), fluent::WithAlpha(t.accent, 0.36f), 1.0f);
    g_surface.DrawVectorIcon(vector_icons::VectorIcon::LaptopBattery, logoRc, SF(19.0f), t.accent);
    g_surface.DrawText(T(L"Control Center"), { SF(62), SF(15), SF(kSidebarW - 12), SF(35) },
                       fluent::FontRole::Subtitle15, t.text, fluent::Align::Left, true, false, rtl);
    const std::wstring ver = std::wstring(L"v") + appversion::wide;
    const float verW = std::min(SF(72), g_surface.MeasureTextWidth(ver, fluent::FontRole::Caption11, g_dpi) + SF(14));
    const fluent::Rect verRc{ SF(62), SF(36), SF(62) + verW, SF(54) };
    g_surface.FillRoundRect(verRc, SF(5.0f), t.control);
    g_surface.StrokeRoundRect(verRc, SF(5.0f), t.border, 1.0f);
    g_surface.DrawText(ver, verRc, fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Center, true, false, false);

    struct NavSpec { const wchar_t* key; wchar_t glyph; };
    const NavSpec navs[5] = {
        { L"Overview", 0xE80F },
        { L"Devices & History", 0xEBA0 },
        { L"System Vitals", 0xE9D9 },
        { L"Appearance", 0xE790 },
        { L"Settings", 0xE713 },
    };

    float y = SF(76);
    for (int i = 0; i < 5; ++i) {
        const fluent::Rect rawRc{ SF(12), y, SF(kSidebarW - 12), y + SF(40) };
        const bool active = (i == g_selectedTab);
        const bool hov = IsZoneHovered(ZoneKind::NavTab, i);
        const bool prs = IsZonePressed(ZoneKind::NavTab, i);
        const fluent::Rect r = prs
            ? fluent::Rect{ rawRc.left + 0.75f, rawRc.top + 0.75f, rawRc.right - 0.75f, rawRc.bottom - 0.75f }
            : rawRc;
        if (prs) {
            g_surface.FillRoundRect(r, SF(8.0f), t.controlPressed);
        } else if (active) {
            g_surface.FillRoundRect(r, SF(8.0f), t.cardActive);
            g_surface.StrokeRoundRect(r, SF(8.0f), t.borderStrong, 1.0f);
        } else if (hov) {
            g_surface.FillRoundRect(r, SF(8.0f), t.cardHover);
        }

        const fluent::Color icCol = active ? t.accent : (hov ? t.text : t.textSecondary);
        const fluent::Color fg = active ? t.text : (hov ? t.text : t.textSecondary);
        g_surface.DrawText(std::wstring(1, navs[i].glyph),
                           { r.left + SF(14), r.top, r.left + SF(34), r.bottom },
                           fluent::FontRole::Icon16, icCol, fluent::Align::Center, false, false, false);
        g_surface.DrawText(T(navs[i].key),
                           { r.left + SF(42), r.top, r.right - SF(10), r.bottom },
                           active ? fluent::FontRole::BodyBold13 : fluent::FontRole::Body13,
                           fg, fluent::Align::Left, true, false, rtl);
        AddZone(rawRc, sClip, ZoneKind::NavTab, i, 0, true);
        y += SF(46);
    }

    // Animated active tab indicator pill
    {
        const float iy = SF(76.0f + g_navTabPos * 46.0f + 9.0f);
        g_surface.FillRoundRect({ SF(15), iy, SF(18.5f), iy + SF(22) }, SF(1.75f), t.accent);
    }

    // Footer status & refresh button
    const float botPad = SF(16);
    const fluent::Rect refRc{ SF(14), static_cast<float>(height) - botPad - SF(34), SF(kSidebarW - 14),
                              static_cast<float>(height) - botPad };
    g_surface.DrawPillButton(refRc, SF(8.0f), T(L"Refresh now"), 0xE72C, false,
                             IsZoneHovered(ZoneKind::SidebarRefresh), true, t,
                             IsZonePressed(ZoneKind::SidebarRefresh));
    AddZone(refRc, sClip, ZoneKind::SidebarRefresh, 0, 0, true);

    int connCount = 0;
    for (const auto& d : g_devices) if (d.connected) ++connCount;
    const std::wstring summary = g_devices.empty()
        ? T(L"No devices with battery info found")
        : (std::to_wstring(connCount) + L" / " + std::to_wstring(g_devices.size()) + L" " + T(L"Connected"));
    g_surface.DrawText(summary, { SF(16), refRc.top - SF(26), SF(kSidebarW - 16), refRc.top - SF(6) },
                       fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Center, true, false, rtl);

    if (g_kbFocusVisible) {
        const int fi = FindZoneIndex(g_focusId);
        if (fi >= 0 && g_zones[fi].sidebar) {
            g_surface.DrawFocusRing(fluent::FromRECT(g_zones[fi].rc), SF(8.0f), t);
        }
    }
}

// Forward declaration for recursive settings / subpage renderer
int PaintSettingsRowsBlock(const std::vector<panel::Row>& rows, const RECT& clip, const fluent::Theme& t,
                           float left, float right, float startY);

int PaintSubpageView(const RECT& area, const fluent::Theme& t) {
    SubpageFrame& f = g_subStack.back();
    const bool rtl = i18n::Rtl();
    const float pad = SF(kPad);
    const float maxW = std::min(static_cast<float>(area.right - area.left) - 2.0f * pad, SF(840.0f));
    const float left = static_cast<float>(area.left) + pad;
    const float right = left + maxW;
    float y = static_cast<float>(area.top) + pad - static_cast<float>(g_subScrollY);

    // Interactive WinUI BreadcrumbBar (RootTab > Intermediate... > Current)
    {
        float bx = left;
        const float bh = SF(24);
        const std::wstring rootLbl = RootTabTitle(g_selectedTab);
        const float rw = std::min(SF(180), g_surface.MeasureTextWidth(rootLbl, fluent::FontRole::CaptionBold11, g_dpi) + SF(12));
        const fluent::Rect rRc{ bx, y, bx + rw, y + bh };
        const bool rHov = IsZoneHovered(ZoneKind::BreadcrumbStep, 0);
        if (rHov) g_surface.FillRoundRect(rRc, SF(5.0f), t.cardHover);
        g_surface.DrawText(rootLbl, rRc, fluent::FontRole::CaptionBold11,
                           rHov ? t.text : t.textSecondary, fluent::Align::Center, true, false, rtl);
        AddZone(rRc, area, ZoneKind::BreadcrumbStep, 0);
        bx = rRc.right + SF(4);

        for (size_t s = 0; s < g_subStack.size(); ++s) {
            g_surface.DrawText(L"›", { bx, y, bx + SF(12), y + bh }, fluent::FontRole::Caption11,
                               t.textDisabled, fluent::Align::Center);
            bx += SF(14);
            const std::wstring& sl = g_subStack[s].model.title;
            const bool isLast = (s + 1 == g_subStack.size());
            const float sw = std::min(right - bx,
                                      g_surface.MeasureTextWidth(sl, fluent::FontRole::CaptionBold11, g_dpi) + SF(12));
            if (sw <= SF(12)) break;
            const fluent::Rect sRc{ bx, y, bx + sw, y + bh };
            if (!isLast) {
                const bool sHov = IsZoneHovered(ZoneKind::BreadcrumbStep, static_cast<int>(s + 1));
                if (sHov) g_surface.FillRoundRect(sRc, SF(5.0f), t.cardHover);
                g_surface.DrawText(sl, sRc, fluent::FontRole::CaptionBold11,
                                   sHov ? t.text : t.textSecondary, fluent::Align::Center, true, false, rtl);
                AddZone(sRc, area, ZoneKind::BreadcrumbStep, static_cast<int>(s + 1));
            } else {
                g_surface.DrawText(sl, sRc, fluent::FontRole::CaptionBold11, t.text,
                                   fluent::Align::Left, true, false, rtl);
            }
            bx = sRc.right + SF(4);
        }
        y += bh + SF(8);
    }

    // Subpage header bar with Back button
    const fluent::Rect backRc{ left, y, left + SF(96), y + SF(34) };
    g_surface.DrawPillButton(backRc, SF(8.0f), T(L"Back"), rtl ? 0xE72A : 0xE72B, false,
                             IsZoneHovered(ZoneKind::SubBack), true, t, IsZonePressed(ZoneKind::SubBack));
    AddZone(backRc, area, ZoneKind::SubBack);
    g_surface.DrawText(f.model.title, { backRc.right + SF(14), y, right, y + (f.model.subtitle.empty() ? SF(34) : SF(22)) },
                       fluent::FontRole::Title18, t.text, fluent::Align::Left, true, false, rtl);
    if (!f.model.subtitle.empty()) {
        g_surface.DrawText(f.model.subtitle, { backRc.right + SF(14), y + SF(22), right, y + SF(38) },
                           fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
    }
    y += SF(48);

    g_editVisible = false;
    g_editBoxRc = RECT{};
    if (f.model.input.present) {
        const float cardH = SF(116) + (!f.errorText.empty() ? SF(22) : 0.0f);
        const fluent::Rect card{ left, y, right, y + cardH };
        g_surface.DrawCard(card, SF(10.0f), t);
        const float iL = card.left + SF(16);
        const float iR = card.right - SF(16);
        g_surface.DrawText(f.model.input.label, { iL, card.top + SF(10), iR, card.top + SF(30) },
                           fluent::FontRole::CaptionBold11, t.textSecondary, fluent::Align::Left, true, false, rtl);
        const fluent::Rect ebox{ iL, card.top + SF(34), iR, card.top + SF(68) };
        g_surface.FillRoundRect(ebox, SF(6.0f), t.editBg);
        g_surface.StrokeRoundRect(ebox, SF(6.0f), t.borderStrong, 1.0f);
        if (g_editFocused) {
            g_surface.FillRect({ ebox.left + SF(4), ebox.bottom - SF(2), ebox.right - SF(4), ebox.bottom }, t.accent);
        }
        g_editBoxRc = fluent::ToRECT(ebox);
        g_editVisible = (ebox.bottom > static_cast<float>(area.top) + SF(4)) &&
                        (ebox.top < static_cast<float>(area.bottom) - SF(4));

        const float btnY = card.top + SF(76);
        const std::wstring subLbl = f.model.input.submitLabel.empty() ? T(L"Save") : f.model.input.submitLabel;
        const float subW = std::max(SF(110), g_surface.MeasureTextWidth(subLbl, fluent::FontRole::BodyBold13, g_dpi) + SF(32));
        const fluent::Rect subRc{ iR - subW, btnY, iR, btnY + SF(30) };
        g_surface.DrawPillButton(subRc, SF(6.0f), subLbl, 0, true, IsZoneHovered(ZoneKind::SubSubmit), true, t,
                                 IsZonePressed(ZoneKind::SubSubmit));
        AddZone(subRc, area, ZoneKind::SubSubmit);
        if (!f.model.input.resetLabel.empty()) {
            const float rstW = std::max(SF(148),
                                        g_surface.MeasureTextWidth(f.model.input.resetLabel, fluent::FontRole::Body13, g_dpi) + SF(28));
            const fluent::Rect rstRc{ subRc.left - SF(8) - rstW, btnY, subRc.left - SF(8), btnY + SF(30) };
            g_surface.DrawPillButton(rstRc, SF(6.0f), f.model.input.resetLabel, 0, false,
                                     IsZoneHovered(ZoneKind::SubReset), f.model.input.resetEnabled, t,
                                     IsZonePressed(ZoneKind::SubReset));
            if (f.model.input.resetEnabled && f.model.input.resetCmd) {
                AddZone(rstRc, area, ZoneKind::SubReset, 0, f.model.input.resetCmd);
            }
        }
        if (!f.errorText.empty()) {
            g_surface.DrawText(f.errorText, { iL, card.bottom - SF(24), iR, card.bottom - SF(4) },
                               fluent::FontRole::Caption11, t.red, fluent::Align::Left, true, false, rtl);
        }
        y += cardH + S(12);
    }

    const auto& items = f.model.items;
    std::vector<fluent::Rect> itemRects(items.size());
    float tmpY = y;
    for (size_t i = 0; i < items.size(); ++i) {
        float h = SF(42);
        if (items[i].kind == panel::OptionKind::Header) h = SF(28);
        else if (items[i].kind == panel::OptionKind::Separator) h = SF(10);
        else if (items[i].kind == panel::OptionKind::Info) h = items[i].sublabel.empty() ? SF(36) : SF(46);
        else if (!items[i].sublabel.empty()) h = SF(52);
        itemRects[i] = { left, tmpY, right, tmpY + h };
        tmpY += h;
    }

    struct Span { size_t first, last; float top, bottom; };
    std::vector<Span> cards;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].kind == panel::OptionKind::Header || items[i].kind == panel::OptionKind::Separator) continue;
        if (cards.empty() || items[i - 1].kind == panel::OptionKind::Header || items[i - 1].kind == panel::OptionKind::Separator) {
            cards.push_back({ i, i, itemRects[i].top, itemRects[i].bottom });
        } else {
            cards.back().last = i;
            cards.back().bottom = itemRects[i].bottom;
        }
    }
    for (const auto& cs : cards) {
        g_surface.DrawCard({ left, cs.top, right, cs.bottom }, SF(10.0f), t);
        for (size_t i = cs.first; i < cs.last; ++i) {
            const float dy = itemRects[i].bottom;
            g_surface.FillRect({ left + SF(16), dy - 1.0f, right - SF(16), dy }, t.divider);
        }
    }

    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        const fluent::Rect& r = itemRects[i];
        if (it.kind == panel::OptionKind::Separator) continue;
        if (it.kind == panel::OptionKind::Header) {
            g_surface.DrawText(it.label, { r.left + SF(4), r.top + SF(4), r.right - SF(4), r.bottom },
                               fluent::FontRole::CaptionBold11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            continue;
        }
        const bool hov = IsZoneHovered(ZoneKind::SubItem, static_cast<int>(i)) && !it.grayed;
        const bool prs = IsZonePressed(ZoneKind::SubItem, static_cast<int>(i)) && !it.grayed;
        if ((hov || prs) && it.kind != panel::OptionKind::Info) {
            const fluent::Color bgFill = prs
                ? (it.destructive ? fluent::WithAlpha(t.red, 0.24f) : t.controlPressed)
                : (it.destructive ? fluent::WithAlpha(t.red, 0.14f) : t.cardHover);
            g_surface.FillRoundRect({ r.left + SF(4), r.top + SF(3), r.right - SF(4), r.bottom - SF(3) }, SF(7.0f), bgFill);
        }
        const fluent::Color fg = it.grayed ? t.textDisabled
                               : it.destructive ? ((hov || prs) ? t.red : t.text)
                               : it.kind == panel::OptionKind::Info ? t.textSecondary : t.text;
        float tL = r.left + SF(16);
        float tR = r.right - SF(16);
        if (it.kind == panel::OptionKind::Radio) {
            const float cy = (r.top + r.bottom) * 0.5f;
            const float ro = SF(8.5f);
            const fluent::Rect ring{ tL, cy - ro, tL + ro * 2.0f, cy + ro };
            g_surface.FillRoundRect(ring, ro, it.checked ? t.accent : t.control);
            if (!it.checked) g_surface.StrokeRoundRect(ring, ro, hov ? t.accent : t.borderStrong, 1.25f);
            else {
                const float ri = SF(3.5f);
                const float cx = tL + ro;
                g_surface.FillRoundRect({ cx - ri, cy - ri, cx + ri, cy + ri }, ri, t.onAccent);
            }
            tL = ring.right + SF(12);
        } else if (it.glyph != 0) {
            g_surface.DrawText(std::wstring(1, it.glyph), { tL, r.top, tL + SF(20), r.bottom },
                               fluent::FontRole::Icon13, (it.destructive && (hov || prs)) ? t.red : t.textSecondary,
                               fluent::Align::Center, false, false, false);
            tL += SF(28);
        }
        if (it.kind == panel::OptionKind::Toggle) {
            const float cy = (r.top + r.bottom) * 0.5f;
            const fluent::Rect sw{ tR - SF(40), cy - SF(10), tR, cy + SF(10) };
            g_surface.DrawSwitch(sw, SwitchProgress(it.cmd, it.checked), hov, prs, it.grayed, t);
            tR = sw.left - SF(10);
        } else if (it.kind == panel::OptionKind::Action && (it.subPopupId != 0 || it.cmd != 0)) {
            g_surface.DrawText(std::wstring(1, rtl ? 0xE76B : 0xE76C), { tR - SF(16), r.top, tR, r.bottom },
                               fluent::FontRole::Icon13, t.textSecondary, fluent::Align::Center, false, false, false);
            tR -= SF(20);
        }
        if (it.sublabel.empty()) {
            g_surface.DrawText(it.label, { tL, r.top, std::max(tL + 4.0f, tR), r.bottom },
                               fluent::FontRole::Body13, fg, fluent::Align::Left, true, false, rtl);
        } else {
            const float mid = (r.top + r.bottom) * 0.5f;
            g_surface.DrawText(it.label, { tL, r.top + SF(5), tR, mid },
                               fluent::FontRole::BodyBold13, fg, fluent::Align::Left, true, false, rtl);
            g_surface.DrawText(it.sublabel, { tL, mid, tR, r.bottom - SF(5) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
        }
        if (!it.grayed && it.kind != panel::OptionKind::Info && (it.cmd != 0 || it.subPopupId != 0)) {
            AddZone(r, area, ZoneKind::SubItem, static_cast<int>(i));
        }
    }
    SyncEditControl(false);
    return static_cast<int>(tmpY + static_cast<float>(g_subScrollY) - static_cast<float>(area.top) + SF(20));
}

int PaintSettingsRowsBlock(const std::vector<panel::Row>& rows, const RECT& clip, const fluent::Theme& t,
                           float left, float right, float startY) {
    const bool rtl = i18n::Rtl();
    float y = startY;
    std::vector<fluent::Rect> rowRects(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& r = rows[i];
        float h = SF(42);
        if (r.kind == panel::RowKind::SectionHeader) {
            if (i > 0) y += SF(8);
            h = SF(30);
        } else {
            if (i > 0 && r.newCard && rows[i - 1].kind != panel::RowKind::SectionHeader) y += SF(8);
            if (r.kind == panel::RowKind::DeviceCard) h = r.batteryPct >= 0 ? SF(64) : SF(58);
            else if (r.kind == panel::RowKind::SystemHeader) h = r.sublabel.empty() ? SF(50) : SF(58);
            else if (r.kind == panel::RowKind::Toggle) h = !r.sublabel.empty() ? SF(54) : (r.indented ? SF(38) : SF(42));
            else if (r.kind == panel::RowKind::Choice) h = !r.sublabel.empty() ? SF(54) : SF(42);
            else if (r.kind == panel::RowKind::Action) h = SF(40);
            else if (r.kind == panel::RowKind::Segmented) h = SF(50);
        }
        rowRects[i] = { left, y, right, y + h };
        y += h;
    }

    struct Span { size_t first, last; float top, bottom; };
    std::vector<Span> cards;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].kind == panel::RowKind::SectionHeader) continue;
        if (cards.empty() || rows[i].newCard || rows[i - 1].kind == panel::RowKind::SectionHeader) {
            cards.push_back({ i, i, rowRects[i].top, rowRects[i].bottom });
        } else {
            cards.back().last = i;
            cards.back().bottom = rowRects[i].bottom;
        }
    }
    for (const auto& cs : cards) {
        g_surface.DrawCard({ left, cs.top, right, cs.bottom }, SF(10.0f), t);
        for (size_t i = cs.first; i < cs.last; ++i) {
            const float dy = rowRects[i].bottom;
            g_surface.FillRect({ left + SF(16), dy - 1.0f, right - SF(16), dy }, t.divider);
        }
    }

    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& r = rows[i];
        const fluent::Rect& frc = rowRects[i];
        if (frc.bottom < static_cast<float>(clip.top) - 4.0f || frc.top > static_cast<float>(clip.bottom) + 4.0f) {
            continue;
        }

        if (r.kind == panel::RowKind::SectionHeader) {
            g_surface.DrawText(r.label, { frc.left + SF(4), frc.top + SF(4), frc.right - SF(4), frc.bottom },
                               fluent::FontRole::CaptionBold11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            continue;
        }

        const fluent::Color mainFg = (r.grayed || r.dim) ? t.textSecondary : t.text;
        const float iL = frc.left + SF(16) + (r.indented ? SF(24) : 0.0f);
        const float iR = frc.right - SF(16);
        const float cy = (frc.top + frc.bottom) * 0.5f;

        if (r.kind == panel::RowKind::DeviceCard) {
            const fluent::Rect sw{ iR - SF(40), cy - SF(10), iR, cy + SF(10) };
            const float bSz = SF(26);
            const float bTop = cy - bSz * 0.5f;
            const fluent::Rect mr{ sw.left - SF(10) - bSz, bTop, sw.left - SF(10), bTop + bSz };
            const fluent::Rect dn{ mr.left - SF(4) - bSz, bTop, mr.left - SF(4), bTop + bSz };
            const fluent::Rect up{ dn.left - SF(4) - bSz, bTop, dn.left - SF(4), bTop + bSz };

            const bool prs = !r.grayed && IsZonePressed(ZoneKind::SettingsRow, static_cast<int>(i), r.id2);
            const bool anyHov = !r.grayed && (IsZoneHovered(ZoneKind::SettingsRow, static_cast<int>(i), r.id2) ||
                                              IsZoneHovered(ZoneKind::SettingsMore, static_cast<int>(i), r.id2) ||
                                              IsZoneHovered(ZoneKind::SettingsUp, static_cast<int>(i), r.upId) ||
                                              IsZoneHovered(ZoneKind::SettingsDown, static_cast<int>(i), r.downId) ||
                                              IsZoneHovered(ZoneKind::SettingsSwitch, static_cast<int>(i), r.id));
            if (prs || anyHov) {
                g_surface.FillRoundRect({ frc.left + SF(3), frc.top + SF(3), frc.right - SF(3), frc.bottom - SF(3) },
                                        SF(7.0f), prs ? t.controlPressed : t.cardHover);
            }

            const fluent::Rect iconRc{ iL, cy - SF(18), iL + SF(36), cy + SF(18) };
            const fluent::Color acc = (r.hasAccent && !r.dim && !r.grayed) ? fluent::FromColorRef(r.accentColor) : mainFg;
            g_surface.FillRoundRect(iconRc, SF(8.0f),
                                    (r.hasAccent && !r.dim && !r.grayed) ? fluent::WithAlpha(acc, 0.16f) : t.control);
            if (r.vectorIcon != vector_icons::VectorIcon::None) {
                g_surface.DrawVectorIcon(r.vectorIcon, iconRc, SF(18.0f), acc);
            } else if (r.glyph) {
                g_surface.DrawText(std::wstring(1, r.glyph), iconRc, fluent::FontRole::Icon16, acc,
                                   fluent::Align::Center, false, false, false);
            }

            g_surface.DrawMiniButton(up, SF(6.0f), 0xE74A, r.canUp && !r.grayed,
                                     IsZoneHovered(ZoneKind::SettingsUp, static_cast<int>(i), r.upId), t,
                                     IsZonePressed(ZoneKind::SettingsUp, static_cast<int>(i), r.upId));
            g_surface.DrawMiniButton(dn, SF(6.0f), 0xE74B, r.canDown && !r.grayed,
                                     IsZoneHovered(ZoneKind::SettingsDown, static_cast<int>(i), r.downId), t,
                                     IsZonePressed(ZoneKind::SettingsDown, static_cast<int>(i), r.downId));
            g_surface.DrawMiniButton(mr, SF(6.0f), 0xE712, !r.grayed && r.id2 != 0,
                                     IsZoneHovered(ZoneKind::SettingsMore, static_cast<int>(i), r.id2), t,
                                     IsZonePressed(ZoneKind::SettingsMore, static_cast<int>(i), r.id2));
            g_surface.DrawSwitch(sw, SwitchProgress(r.id, r.on),
                                 IsZoneHovered(ZoneKind::SettingsSwitch, static_cast<int>(i), r.id),
                                 IsZonePressed(ZoneKind::SettingsSwitch, static_cast<int>(i), r.id), r.grayed, t);

            if (!r.grayed) {
                if (r.id2) AddZone(frc, clip, ZoneKind::SettingsRow, static_cast<int>(i), r.id2);
                if (r.canUp && r.upId) AddZone(up, clip, ZoneKind::SettingsUp, static_cast<int>(i), r.upId);
                if (r.canDown && r.downId) AddZone(dn, clip, ZoneKind::SettingsDown, static_cast<int>(i), r.downId);
                if (r.id2) AddZone(mr, clip, ZoneKind::SettingsMore, static_cast<int>(i), r.id2);
                if (r.id) AddZone(sw, clip, ZoneKind::SettingsSwitch, static_cast<int>(i), r.id);
            }

            const float tL = iconRc.right + SF(12);
            const float tR = up.left - SF(10);
            const float mid = cy - (r.batteryPct >= 0 ? SF(3) : 0.0f);
            g_surface.DrawText(r.label, { tL, frc.top + SF(7), tR, mid + SF(1) },
                               fluent::FontRole::BodyBold13, mainFg, fluent::Align::Left, true, false, rtl);
            g_surface.DrawText(r.sublabel, { tL, mid + SF(1), tR, mid + SF(19) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            if (r.batteryPct >= 0) {
                const float by = frc.bottom - SF(9.5f);
                const fluent::Color barCol = r.charging ? t.blue : (r.low ? t.red : (r.dim ? t.textSecondary : t.green));
                g_surface.DrawProgressBar({ tL, by, tR, by + SF(3.5f) },
                                          static_cast<float>(std::clamp(r.batteryPct, 0, 100)) / 100.0f, barCol, t.border);
            }
        } else if (r.kind == panel::RowKind::SystemHeader) {
            float x = iR;
            fluent::Rect sw{};
            if (r.hasSwitch) {
                sw = { x - SF(40), cy - SF(10), x, cy + SF(10) };
                x = sw.left - SF(10);
            }
            const float bSz = SF(26);
            const float bTop = cy - bSz * 0.5f;
            const fluent::Rect dn{ x - bSz, bTop, x, bTop + bSz };
            const fluent::Rect up{ dn.left - SF(4) - bSz, bTop, dn.left - SF(4), bTop + bSz };

            const fluent::Rect iconRc{ iL, cy - SF(16), iL + SF(32), cy + SF(16) };
            const fluent::Color acc = (r.hasAccent && !r.grayed) ? fluent::FromColorRef(r.accentColor) : mainFg;
            g_surface.FillRoundRect(iconRc, SF(8.0f),
                                    (r.hasAccent && !r.grayed && !r.dim) ? fluent::WithAlpha(acc, 0.16f) : t.control);
            if (r.vectorIcon != vector_icons::VectorIcon::None) {
                g_surface.DrawVectorIcon(r.vectorIcon, iconRc, SF(17.0f), acc);
            } else if (r.glyph) {
                g_surface.DrawText(std::wstring(1, r.glyph), iconRc, fluent::FontRole::Icon16, acc,
                                   fluent::Align::Center, false, false, false);
            }

            g_surface.DrawMiniButton(up, SF(6.0f), 0xE74A, r.canUp && !r.grayed,
                                     IsZoneHovered(ZoneKind::SettingsUp, static_cast<int>(i), r.upId), t,
                                     IsZonePressed(ZoneKind::SettingsUp, static_cast<int>(i), r.upId));
            g_surface.DrawMiniButton(dn, SF(6.0f), 0xE74B, r.canDown && !r.grayed,
                                     IsZoneHovered(ZoneKind::SettingsDown, static_cast<int>(i), r.downId), t,
                                     IsZonePressed(ZoneKind::SettingsDown, static_cast<int>(i), r.downId));
            if (r.hasSwitch) {
                g_surface.DrawSwitch(sw, SwitchProgress(r.id, r.on),
                                     IsZoneHovered(ZoneKind::SettingsSwitch, static_cast<int>(i), r.id),
                                     IsZonePressed(ZoneKind::SettingsSwitch, static_cast<int>(i), r.id), r.grayed, t);
            }

            if (!r.grayed) {
                if (r.hasSwitch && r.id) AddZone(frc, clip, ZoneKind::SettingsSwitch, static_cast<int>(i), r.id);
                if (r.canUp && r.upId) AddZone(up, clip, ZoneKind::SettingsUp, static_cast<int>(i), r.upId);
                if (r.canDown && r.downId) AddZone(dn, clip, ZoneKind::SettingsDown, static_cast<int>(i), r.downId);
                if (r.hasSwitch && r.id) AddZone(sw, clip, ZoneKind::SettingsSwitch, static_cast<int>(i), r.id);
            }

            const float badgeR = up.left - SF(10);
            const float tL = iconRc.right + SF(12);
            float tR = badgeR;
            if (!r.value.empty()) {
                const float bw = std::min(g_surface.MeasureTextWidth(r.value, fluent::FontRole::Caption11) + SF(16),
                                          std::max(SF(48), (badgeR - tL) * 0.5f));
                const fluent::Rect brc{ badgeR - bw, cy - SF(12), badgeR, cy + SF(12) };
                g_surface.FillRoundRect(brc, SF(6.0f), t.control);
                g_surface.StrokeRoundRect(brc, SF(6.0f), t.border, 1.0f);
                g_surface.DrawText(r.value, { brc.left + SF(6), brc.top, brc.right - SF(6), brc.bottom },
                                   fluent::FontRole::Caption11, r.dim ? t.textSecondary : t.text,
                                   fluent::Align::Center, true, false, false);
                tR = brc.left - SF(8);
            }
            if (r.sublabel.empty()) {
                g_surface.DrawText(r.label, { tL, frc.top, tR, frc.bottom },
                                   fluent::FontRole::BodyBold13, mainFg, fluent::Align::Left, true, false, rtl);
            } else {
                g_surface.DrawText(r.label, { tL, frc.top + SF(7), tR, cy + SF(1) },
                                   fluent::FontRole::BodyBold13, mainFg, fluent::Align::Left, true, false, rtl);
                g_surface.DrawText(r.sublabel, { tL, cy + SF(1), tR, frc.bottom - SF(7) },
                                   fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            }
        } else if (r.kind == panel::RowKind::Segmented) {
            const fluent::Rect track{ iL, frc.top + SF(7), iR, frc.bottom - SF(7) };
            const float midX = (track.left + track.right) * 0.5f;
            const fluent::Rect segL{ track.left + SF(3), track.top + SF(3), midX - SF(1), track.bottom - SF(3) };
            const fluent::Rect segR{ midX + SF(1), track.top + SF(3), track.right - SF(3), track.bottom - SF(3) };
            g_surface.FillRoundRect(track, SF(8.0f), t.control);
            g_surface.StrokeRoundRect(track, SF(8.0f), t.border, 1.0f);
            auto paintSeg = [&](const fluent::Rect& sr, const std::wstring& txt, bool act, bool hov) {
                if (act) g_surface.FillRoundRect(sr, SF(6.0f), t.accent);
                else if (hov) g_surface.FillRoundRect(sr, SF(6.0f), t.cardHover);
                g_surface.DrawText(txt, sr, act ? fluent::FontRole::BodyBold13 : fluent::FontRole::Body13,
                                   act ? t.onAccent : t.text, fluent::Align::Center, true, false, false);
            };
            paintSeg(segL, r.label, r.on, IsZoneHovered(ZoneKind::SettingsSegLeft, static_cast<int>(i), r.id));
            paintSeg(segR, r.sublabel, !r.on, IsZoneHovered(ZoneKind::SettingsSegRight, static_cast<int>(i), r.id2));
            if (!r.grayed) {
                AddZone(segL, clip, ZoneKind::SettingsSegLeft, static_cast<int>(i), r.id);
                AddZone(segR, clip, ZoneKind::SettingsSegRight, static_cast<int>(i), r.id2);
            }
        } else if (r.kind == panel::RowKind::Toggle) {
            const fluent::Rect sw{ iR - SF(40), cy - SF(10), iR, cy + SF(10) };
            const bool hov = !r.grayed && IsZoneHovered(ZoneKind::SettingsSwitch, static_cast<int>(i), r.id);
            const bool prs = !r.grayed && IsZonePressed(ZoneKind::SettingsSwitch, static_cast<int>(i), r.id);
            if (hov || prs) {
                g_surface.FillRoundRect({ frc.left + SF(3), frc.top + SF(3), frc.right - SF(3), frc.bottom - SF(3) },
                                        SF(7.0f), prs ? t.controlPressed : t.cardHover);
            }
            if (r.sublabel.empty()) {
                g_surface.DrawText(r.label, { iL, frc.top, sw.left - SF(12), frc.bottom },
                                   fluent::FontRole::Body13,
                                   mainFg, fluent::Align::Left, true, false, rtl);
            } else {
                g_surface.DrawText(r.label, { iL, frc.top + SF(7), sw.left - SF(12), cy + SF(1) },
                                   fluent::FontRole::Body13,
                                   mainFg, fluent::Align::Left, true, false, rtl);
                g_surface.DrawText(r.sublabel, { iL, cy + SF(1), sw.left - SF(12), frc.bottom - SF(6) },
                                   fluent::FontRole::Caption11,
                                   t.textSecondary, fluent::Align::Left, true, false, rtl);
            }
            g_surface.DrawSwitch(sw, SwitchProgress(r.id, r.on), hov, prs, r.grayed, t);
            if (!r.grayed && r.id) AddZone(frc, clip, ZoneKind::SettingsSwitch, static_cast<int>(i), r.id);
        } else if (r.kind == panel::RowKind::Choice) {
            const bool hov = !r.grayed && IsZoneHovered(ZoneKind::SettingsRow, static_cast<int>(i), r.id);
            const bool prs = !r.grayed && IsZonePressed(ZoneKind::SettingsRow, static_cast<int>(i), r.id);
            if (hov || prs) {
                g_surface.FillRoundRect({ frc.left + SF(3), frc.top + SF(3), frc.right - SF(3), frc.bottom - SF(3) },
                                        SF(7.0f), prs ? t.controlPressed : t.cardHover);
            }
            float tR = iR - SF(12);
            const wchar_t chev = rtl ? 0xE76B : 0xE76C;
            if (!r.value.empty()) {
                const float pw = std::min(g_surface.MeasureTextWidth(r.value, fluent::FontRole::Caption11, g_dpi) + SF(34),
                                          std::max(SF(80), (iR - iL) * 0.45f));
                const fluent::Rect prc{ iR - pw, cy - SF(14), iR, cy + SF(14) };
                g_surface.FillRoundRect(prc, SF(6.0f), prs ? t.controlPressed : (hov ? t.controlHover : t.control));
                g_surface.StrokeRoundRect(prc, SF(6.0f), hov ? t.borderStrong : t.border, 1.0f);
                g_surface.DrawText(r.value, { prc.left + SF(10), prc.top, prc.right - SF(22), prc.bottom },
                                   fluent::FontRole::Caption11, mainFg, fluent::Align::Left, true, false, rtl);
                g_surface.DrawText(std::wstring(1, chev), { prc.right - SF(20), prc.top, prc.right - SF(6), prc.bottom },
                                   fluent::FontRole::Icon13, t.textSecondary, fluent::Align::Center, false, false, false);
                tR = prc.left - SF(12);
            }
            if (r.sublabel.empty()) {
                g_surface.DrawText(r.label, { iL, frc.top, tR, frc.bottom },
                                   fluent::FontRole::Body13, mainFg, fluent::Align::Left, true, false, rtl);
            } else {
                g_surface.DrawText(r.label, { iL, frc.top + SF(7), tR, cy + SF(1) },
                                   fluent::FontRole::Body13, mainFg, fluent::Align::Left, true, false, rtl);
                g_surface.DrawText(r.sublabel, { iL, cy + SF(1), tR, frc.bottom - SF(6) },
                                   fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            }
            if (!r.grayed && r.id) AddZone(frc, clip, ZoneKind::SettingsRow, static_cast<int>(i), r.id);
        } else if (r.kind == panel::RowKind::Action) {
            const bool hov = !r.grayed && r.id && IsZoneHovered(ZoneKind::SettingsRow, static_cast<int>(i), r.id);
            const bool prs = !r.grayed && r.id && IsZonePressed(ZoneKind::SettingsRow, static_cast<int>(i), r.id);
            if (hov || prs) {
                g_surface.FillRoundRect({ frc.left + SF(3), frc.top + SF(3), frc.right - SF(3), frc.bottom - SF(3) },
                                        SF(7.0f), prs ? t.controlPressed : t.cardHover);
            }
            float tR = iR;
            if (r.id) {
                g_surface.DrawText(std::wstring(1, rtl ? 0xE76B : 0xE76C), { iR - SF(16), frc.top, iR, frc.bottom },
                                   fluent::FontRole::Icon13, t.textSecondary, fluent::Align::Center, false, false, false);
                tR -= SF(22);
            }
            if (!r.value.empty()) {
                const float bw = std::min(g_surface.MeasureTextWidth(r.value, fluent::FontRole::Caption11, g_dpi) + SF(16),
                                          std::max(SF(48), (tR - iL) * 0.45f));
                const fluent::Rect brc{ tR - bw - SF(4), cy - SF(12), tR - SF(4), cy + SF(12) };
                g_surface.FillRoundRect(brc, SF(6.0f), t.control);
                g_surface.StrokeRoundRect(brc, SF(6.0f), t.border, 1.0f);
                g_surface.DrawText(r.value, { brc.left + SF(6), brc.top, brc.right - SF(6), brc.bottom },
                                   fluent::FontRole::Caption11, r.dim ? t.textSecondary : t.text,
                                   fluent::Align::Center, true, false, false);
                tR = brc.left - SF(8);
            }
            g_surface.DrawText(r.label, { iL, frc.top, tR, frc.bottom },
                               fluent::FontRole::Body13,
                               mainFg, fluent::Align::Left, true, false, rtl);
            if (!r.grayed && r.id) AddZone(frc, clip, ZoneKind::SettingsRow, static_cast<int>(i), r.id);
        }
    }
    return static_cast<int>(y - startY);
}

int PaintOverview(const RECT& area, const fluent::Theme& t) {
    const bool rtl = i18n::Rtl();
    const float pad = SF(kPad);
    const float left = static_cast<float>(area.left) + pad;
    const float right = static_cast<float>(area.right) - pad;
    const float availW = std::max(SF(400), right - left);
    float y = static_cast<float>(area.top) + pad - static_cast<float>(g_scrollY[kTabOverview]);

    g_surface.DrawText(T(L"Overview"), { left, y, right, y + SF(28) },
                       fluent::FontRole::Title18, t.text, fluent::Align::Left, true, false, rtl);
    y += SF(38);

    // Quick System Vitals Summary Strip (clickable pills jumping straight to System Vitals)
    {
        struct QuickPill {
            vector_icons::VectorIcon icon;
            std::wstring label;
            std::wstring val;
            fluent::Color col;
        };
        std::vector<QuickPill> pills;
        pills.push_back({
            vector_icons::VectorIcon::Cpu,
            T(L"CPU"),
            (g_vitals.cpuPct >= 0 ? std::to_wstring(g_vitals.cpuPct) + L"%" : L"-") +
                (g_vitals.cpuTempC >= 0 ? (L" · " + std::to_wstring(g_vitals.cpuTempC) + L"°") : L""),
            g_vitals.cpuTempC >= 90 ? t.red : g_vitals.cpuTempC >= 80 ? t.amber : t.blue,
        });
        pills.push_back({
            vector_icons::VectorIcon::Ram,
            L"RAM",
            g_vitals.ramPct >= 0 ? std::to_wstring(g_vitals.ramPct) + L"%" : L"-",
            t.purple,
        });
        if (g_vitals.gpuAvailable) {
            pills.push_back({
                vector_icons::VectorIcon::Gpu,
                L"GPU",
                (g_vitals.gpuPct >= 0 ? std::to_wstring(g_vitals.gpuPct) + L"%" : L"-") +
                    (g_vitals.gpuTempC >= 0 ? (L" · " + std::to_wstring(g_vitals.gpuTempC) + L"°") : L""),
                g_vitals.gpuTempC >= 90 ? t.red : g_vitals.gpuTempC >= 80 ? t.amber : t.green,
            });
        }
        if (g_vitals.diskAvailable) {
            std::wstring dv = g_vitals.diskTempC >= 0 ? (std::to_wstring(g_vitals.diskTempC) + L" °C")
                            : (g_vitals.diskPct >= 0 ? std::to_wstring(g_vitals.diskPct) + L"%" : L"-");
            pills.push_back({ vector_icons::VectorIcon::Disk, T(L"Storage"), dv, t.amber });
        }
        if (g_vitals.netAvailable) {
            pills.push_back({ vector_icons::VectorIcon::Network, T(L"Network"),
                              g_vitals.netDownFull.empty() ? L"-" : (L"↓ " + g_vitals.netDownFull), t.blue });
        }
        if (g_vitals.batPresent) {
            pills.push_back({ vector_icons::VectorIcon::LaptopBattery, T(L"Laptop battery"),
                              g_vitals.batPct >= 0 ? std::to_wstring(g_vitals.batPct) + L"%" : L"-",
                              g_vitals.batCharging ? t.blue : (g_vitals.batPct <= 15 ? t.red : t.green) });
        }

        const int count = static_cast<int>(pills.size());
        const int cols = (count > 3 && availW < SF(1060)) ? 3 : std::max(1, count);
        const int rows = (count + cols - 1) / cols;
        const float gap = SF(10);
        const float pw = (availW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
        const float ph = SF(58);
        for (int i = 0; i < count; ++i) {
            const int col = i % cols;
            const int row = i / cols;
            const float px = left + static_cast<float>(col) * (pw + gap);
            const float py = y + static_cast<float>(row) * (ph + gap);
            const fluent::Rect pr{ px, py, px + pw, py + ph };
            g_surface.DrawCard(pr, SF(10.0f), t, IsZoneHovered(ZoneKind::OverviewVital, i), false, false,
                               IsZonePressed(ZoneKind::OverviewVital, i));
            const fluent::Rect ic{ pr.left + SF(10), pr.top + SF(13), pr.left + SF(42), pr.top + SF(45) };
            g_surface.FillRoundRect(ic, SF(8.0f), fluent::WithAlpha(pills[i].col, 0.16f));
            g_surface.DrawVectorIcon(pills[i].icon, ic, SF(16.0f), pills[i].col);
            g_surface.DrawText(pills[i].label, { ic.right + SF(8), pr.top + SF(10), pr.right - SF(8), pr.top + SF(27) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            g_surface.DrawText(pills[i].val, { ic.right + SF(8), pr.top + SF(27), pr.right - SF(8), pr.bottom - SF(8) },
                               fluent::FontRole::BodyBold13, t.text, fluent::Align::Left, true, false, false);
            AddZone(pr, area, ZoneKind::OverviewVital, i);
        }
        y += static_cast<float>(rows) * ph + static_cast<float>(std::max(0, rows - 1)) * gap + SF(20);
    }

    g_surface.DrawText(T(L"Devices"), { left, y, right, y + SF(22) },
                       fluent::FontRole::CaptionBold11, t.textSecondary, fluent::Align::Left, true, false, rtl);
    y += SF(28);

    if (g_devices.empty()) {
        const fluent::Rect emptyCard{ left, y, right, y + SF(120) };
        g_surface.DrawCard(emptyCard, SF(12.0f), t);
        g_surface.DrawText(T(L"No devices connected or previously detected."), emptyCard,
                           fluent::FontRole::Body13, t.textSecondary, fluent::Align::Center, false, true, rtl);
        return static_cast<int>(y + SF(140) + static_cast<float>(g_scrollY[kTabOverview]) - static_cast<float>(area.top));
    }

    const int cols = availW >= SF(980) ? 3 : 2;
    const float gap = SF(14);
    const float cardW = (availW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
    const float cardH = SF(166);
    const int64_t now = static_cast<int64_t>(std::time(nullptr));

    for (size_t i = 0; i < g_devices.size(); ++i) {
        const auto& d = g_devices[i];
        const int col = static_cast<int>(i % cols);
        const int row = static_cast<int>(i / cols);
        const float cx = left + static_cast<float>(col) * (cardW + gap);
        const float cy = y + static_cast<float>(row) * (cardH + gap);
        const fluent::Rect card{ cx, cy, cx + cardW, cy + cardH };

        const bool hov = IsZoneHovered(ZoneKind::OverviewDevice, static_cast<int>(i));
        const bool prs = IsZonePressed(ZoneKind::OverviewDevice, static_cast<int>(i));
        const bool sel = (static_cast<int>(i) == g_selectedDeviceIndex);
        g_surface.DrawCard(card, SF(12.0f), t, hov, false, sel, prs);

        const fluent::Color brandCol = DeviceBrandColor(d, t);
        const fluent::Rect iconRc{ card.left + SF(16), card.top + SF(14), card.left + SF(52), card.top + SF(50) };
        g_surface.FillRoundRect(iconRc, SF(8.0f), fluent::WithAlpha(brandCol, 0.18f));
        g_surface.DrawVectorIcon(vector_icons::ForDevice(d.kind, d.via == L"Bluetooth"), iconRc, SF(19.0f), brandCol);

        std::wstring stStr;
        fluent::Color stCol;
        wchar_t stGlyph = 0;
        DeviceStatusBadge(d, t, stStr, stCol, stGlyph);
        const float glyphPad = stGlyph ? SF(16) : 0.0f;
        const float badgeW = std::min(SF(148),
                                      g_surface.MeasureTextWidth(stStr, fluent::FontRole::CaptionBold11, g_dpi) + SF(18) + glyphPad);
        const fluent::Rect badgeRc{ card.right - SF(14) - badgeW, card.top + SF(14), card.right - SF(14), card.top + SF(36) };
        g_surface.FillRoundRect(badgeRc, SF(6.0f), fluent::WithAlpha(stCol, 0.16f));
        if (stGlyph) {
            g_surface.DrawText(std::wstring(1, stGlyph), { badgeRc.left + SF(6), badgeRc.top, badgeRc.left + SF(20), badgeRc.bottom },
                               fluent::FontRole::Icon13, stCol, fluent::Align::Center, false, false, false);
            g_surface.DrawText(stStr, { badgeRc.left + SF(20), badgeRc.top, badgeRc.right - SF(6), badgeRc.bottom },
                               fluent::FontRole::CaptionBold11, stCol, fluent::Align::Left, true, false, rtl);
        } else {
            g_surface.DrawText(stStr, badgeRc, fluent::FontRole::CaptionBold11, stCol, fluent::Align::Center, true, false, rtl);
        }

        g_surface.DrawText(d.name, { iconRc.right + SF(10), card.top + SF(12), badgeRc.left - SF(8), card.top + SF(34) },
                           fluent::FontRole::BodyBold13, t.text, fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(d.via), { iconRc.right + SF(10), card.top + SF(33), badgeRc.left - SF(8), card.top + SF(50) },
                           fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);

        const int pct = d.percent;
        const fluent::Color pctCol = d.charging ? t.blue
                                   : (pct >= 0 && pct <= 20) ? t.red
                                   : (pct >= 0 && pct <= 35) ? t.amber : t.green;
        const std::wstring pctStr = pct >= 0 ? (std::to_wstring(pct) + L"%") : L"—";
        g_surface.DrawText(pctStr, { card.left + SF(16), card.top + SF(58), card.left + SF(104), card.top + SF(96) },
                           fluent::FontRole::Display26, (!d.charging && pct >= 0 && pct <= 20) ? t.red : t.text,
                           fluent::Align::Left, false, false, false);

        g_surface.DrawProgressBar({ card.left + SF(16), card.top + SF(100), card.right * 0.56f + card.left * 0.44f - SF(10), card.top + SF(107) },
                                  pct >= 0 ? static_cast<float>(pct) / 100.0f : 0.0f, pctCol, t.border);

        const auto samples = g_store.For(d.key, now - 86400 * 7, now);
        const fluent::Rect sparkBox{ card.right * 0.56f + card.left * 0.44f, card.top + SF(58), card.right - SF(14), card.top + SF(108) };
        g_surface.FillRoundRect(sparkBox, SF(6.0f), t.chartBg);
        const auto pts = SamplesToChartPoints(samples);
        if (pts.size() >= 2) {
            g_surface.DrawAreaChart({ sparkBox.left + SF(4), sparkBox.top + SF(4), sparkBox.right - SF(4), sparkBox.bottom - SF(4) },
                                    pts, pctCol, SF(1.8f), 0.24f);
        }

        float infoY = card.top + SF(116);
        if (!d.batteries.empty()) {
            std::wstring compStr;
            for (size_t b = 0; b < d.batteries.size(); ++b) {
                if (b > 0) compStr += L"  ·  ";
                compStr += d.batteries[b].name + L": " +
                           (d.batteries[b].percent >= 0 ? std::to_wstring(d.batteries[b].percent) + L"%" : L"—") +
                           (d.batteries[b].charging ? (L" (" + std::wstring(T(L"Charging")) + L")") : L"");
            }
            g_surface.DrawText(compStr, { card.left + SF(16), infoY, card.right - SF(34), infoY + SF(18) },
                               fluent::FontRole::Caption11, t.text, fluent::Align::Left, true, false, rtl);
            infoY += SF(18);
        }

        const auto drain = battery_intelligence::CalculateDrainRate(d.key, d.name, samples, d.percent, d.charging, now);
        std::wstring statsLine;
        if (drain.hasData) {
            statsLine = TF(L"Drain: {rate} · Remaining: ~{hrs} h", {
                { L"rate", drain.rateLabel },
                { L"hrs", std::to_wstring(static_cast<int>(std::round(drain.hoursRemaining))) }
            });
        } else if (d.charging) {
            statsLine = T(L"Currently charging · Runtime estimate paused");
        } else {
            statsLine = TF(L"Drain: {reason}", { { L"reason", drain.statusReason } });
        }
        g_surface.DrawText(statsLine, { card.left + SF(16), infoY, card.right - SF(34), card.bottom - SF(10) },
                           fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(std::wstring(1, rtl ? 0xE76B : 0xE76C),
                           { card.right - SF(28), card.bottom - SF(28), card.right - SF(12), card.bottom - SF(10) },
                           fluent::FontRole::Icon13, hov ? t.accent : t.textSecondary, fluent::Align::Center);

        AddZone(card, area, ZoneKind::OverviewDevice, static_cast<int>(i));
    }

    const int totalRows = static_cast<int>((g_devices.size() + cols - 1) / cols);
    const float bottomY = y + static_cast<float>(totalRows) * (cardH + gap);
    return static_cast<int>(bottomY + static_cast<float>(g_scrollY[kTabOverview]) - static_cast<float>(area.top) + SF(16));
}

float PaintTabHeaderWithSegments(const std::wstring& title, const std::wstring* segNames, int segCount,
                                 int activeSeg, ZoneKind zoneKind, const RECT& area,
                                 const fluent::Theme& t, float left, float right, float y, bool rtl) {
    const float availW = std::max(SF(200), right - left);
    const float titleW = g_surface.MeasureTextWidth(title, fluent::FontRole::Title18, g_dpi);
    float maxSegLbl = 0.0f;
    for (int s = 0; s < segCount; ++s) {
        maxSegLbl = std::max(maxSegLbl, g_surface.MeasureTextWidth(segNames[s], fluent::FontRole::CaptionBold11, g_dpi));
    }
    const float desiredSegW = std::min(availW, std::max(SF(96) * segCount,
                                                        (maxSegLbl + SF(22)) * static_cast<float>(segCount) + SF(8)));
    const bool singleRow = (titleW + SF(18) + desiredSegW) <= availW;

    fluent::Rect segTrack{};
    if (singleRow) {
        g_surface.DrawText(title, { left, y, right - desiredSegW - SF(14), y + SF(34) },
                           fluent::FontRole::Title18, t.text, fluent::Align::Left, true, false, rtl);
        segTrack = { right - desiredSegW, y, right, y + SF(34) };
        y += SF(46);
    } else {
        g_surface.DrawText(title, { left, y, right, y + SF(30) },
                           fluent::FontRole::Title18, t.text, fluent::Align::Left, true, false, rtl);
        y += SF(36);
        segTrack = { left, y, right, y + SF(34) };
        y += SF(44);
    }

    g_surface.FillRoundRect(segTrack, SF(8.0f), t.control);
    g_surface.StrokeRoundRect(segTrack, SF(8.0f), t.border, 1.0f);
    const float eachW = (segTrack.Width() - SF(6)) / static_cast<float>(std::max(1, segCount));
    for (int s = 0; s < segCount; ++s) {
        const fluent::Rect sr{ segTrack.left + SF(3) + eachW * s, segTrack.top + SF(3),
                               segTrack.left + SF(3) + eachW * (s + 1), segTrack.bottom - SF(3) };
        const bool act = (activeSeg == s);
        const bool hov = IsZoneHovered(zoneKind, s);
        const bool prs = IsZonePressed(zoneKind, s);
        if (prs) g_surface.FillRoundRect(sr, SF(6.0f), act ? fluent::WithAlpha(t.accent, 0.78f) : t.controlPressed);
        else if (act) g_surface.FillRoundRect(sr, SF(6.0f), t.accent);
        else if (hov) g_surface.FillRoundRect(sr, SF(6.0f), t.cardHover);
        g_surface.DrawText(segNames[s], sr, act ? fluent::FontRole::CaptionBold11 : fluent::FontRole::Caption11,
                           act ? t.onAccent : t.text, fluent::Align::Center, true, false, false);
        AddZone(sr, area, zoneKind, s);
    }
    return y;
}

int PaintDevicesAndHistory(const RECT& area, const fluent::Theme& t) {
    const bool rtl = i18n::Rtl();
    const float pad = SF(kPad);
    const float left = static_cast<float>(area.left) + pad;
    const float right = static_cast<float>(area.right) - pad;
    float y = static_cast<float>(area.top) + pad - static_cast<float>(g_scrollY[kTabDevices]);

    const std::wstring subNames[4] = {
        T(L"Details & Chart"), T(L"Comparison"), T(L"Charging History"), T(L"Manage & Order")
    };
    y = PaintTabHeaderWithSegments(T(L"Devices & History"), subNames, 4, g_deviceSubTab,
                                   ZoneKind::DeviceSubTab, area, t, left, right, y, rtl);

    const int64_t now = static_cast<int64_t>(std::time(nullptr));

    if (g_deviceSubTab == 3) {
        // ---- Subtab 3: Manage & Order ----
        if (g_settingsLoaded) {
            std::vector<panel::Row> manageRows;
            for (const auto& row : g_settings.tabs[static_cast<int>(panel::Tab::Batteries)]) {
                if (row.group == 0) manageRows.push_back(row);
            }
            const float maxW = std::min(right - left, SF(860.0f));
            y += static_cast<float>(PaintSettingsRowsBlock(manageRows, area, t, left, left + maxW, y));
        }
        return static_cast<int>(y + static_cast<float>(g_scrollY[kTabDevices]) - static_cast<float>(area.top) + SF(20));
    }

    if (g_deviceSubTab == 1) {
        // ---- Subtab 1: Battery Consumption Comparison ----
        const fluent::Rect noteBox{ left, y, right, y + SF(46) };
        g_surface.DrawCard(noteBox, SF(10.0f), t);
        g_surface.DrawText(
            T(L"Notice: Comparisons are percentage-based (%/day). Devices with larger battery capacities may consume more energy (mWh) per percentage point."),
            { noteBox.left + SF(14), noteBox.top + SF(8), noteBox.right - SF(14), noteBox.bottom - SF(6) },
            fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, false, true, rtl);
        y += SF(58);

        const auto list = battery_intelligence::CompareConsumption(g_devices, g_store, now, DeviceKind::Other);
        const float rowH = SF(44);
        const float headH = SF(34);
        const float tableH = headH + std::max(1, static_cast<int>(list.size())) * rowH;
        g_surface.DrawCard({ left, y, right, y + tableH }, SF(10.0f), t);

        const float wTotal = right - left;
        const float c1 = left + SF(16);
        const float c2 = left + wTotal * 0.42f;
        const float c3 = left + wTotal * 0.58f;
        const float c4 = left + wTotal * 0.80f;
        g_surface.DrawText(T(L"Device"), { c1, y, c2 - SF(8), y + headH }, fluent::FontRole::CaptionBold11, t.textSecondary,
                           fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(L"Category"), { c2, y, c3 - SF(8), y + headH }, fluent::FontRole::CaptionBold11, t.textSecondary,
                           fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(L"Drain Rate"), { c3, y, c4 - SF(8), y + headH }, fluent::FontRole::CaptionBold11, t.textSecondary,
                           fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(L"Est. Full Runtime"), { c4, y, right - SF(16), y + headH }, fluent::FontRole::CaptionBold11, t.textSecondary,
                           fluent::Align::Left, true, false, rtl);
        g_surface.FillRect({ left + SF(14), y + headH, right - SF(14), y + headH + 1.0f }, t.divider);
        y += headH;

        if (list.empty()) {
            g_surface.DrawText(T(L"No devices connected or previously detected."), { left + SF(16), y, right - SF(16), y + rowH },
                               fluent::FontRole::Body13, t.textSecondary, fluent::Align::Center, false, false, rtl);
            y += rowH;
        } else {
            for (size_t i = 0; i < list.size(); ++i) {
                const auto& item = list[i];
                const fluent::Rect ic{ c1, y + (rowH - SF(26)) * 0.5f, c1 + SF(26), y + (rowH + SF(26)) * 0.5f };
                g_surface.FillRoundRect(ic, SF(6.0f), t.control);
                g_surface.DrawVectorIcon(vector_icons::ForDevice(item.kind, false), ic, SF(14.0f), t.accent);
                g_surface.DrawText(item.name, { ic.right + SF(10), y, c2 - SF(8), y + rowH },
                                   fluent::FontRole::BodyBold13, t.text, fluent::Align::Left, true, false, rtl);
                g_surface.DrawText(KindToString(item.kind), { c2, y, c3 - SF(8), y + rowH },
                                   fluent::FontRole::Body13, t.textSecondary, fluent::Align::Left, true, false, rtl);
                g_surface.DrawText(item.rateText, { c3, y, c4 - SF(8), y + rowH },
                                   fluent::FontRole::BodyBold13, item.hasData ? t.blue : t.textSecondary,
                                   fluent::Align::Left, true, false, false);
                g_surface.DrawText(item.runtimeText, { c4, y, right - SF(16), y + rowH },
                                   fluent::FontRole::BodyBold13, item.hasData ? t.green : t.textSecondary,
                                   fluent::Align::Left, true, false, false);
                y += rowH;
                if (i + 1 < list.size()) g_surface.FillRect({ left + SF(14), y - 1.0f, right - SF(14), y }, t.divider);
            }
        }
        return static_cast<int>(y + static_cast<float>(g_scrollY[kTabDevices]) - static_cast<float>(area.top) + SF(20));
    }

    if (g_deviceSubTab == 2) {
        // ---- Subtab 2: Charging Session History ----
        const auto sessions = battery_intelligence::GetAllChargingHistory();
        const float rowH = SF(42);
        const float headH = SF(34);
        const size_t showN = std::max<size_t>(1, sessions.size());
        const float tableH = headH + showN * rowH;
        g_surface.DrawCard({ left, y, right, y + tableH }, SF(10.0f), t);

        const float wTotal = right - left;
        const float c1 = left + SF(16);
        const float c2 = left + wTotal * 0.23f;
        const float c3 = left + wTotal * 0.53f;
        const float c4 = left + wTotal * 0.72f;
        const float c5 = left + wTotal * 0.84f;
        g_surface.DrawText(T(L"Date & Time"), { c1, y, c2 - SF(8), y + headH }, fluent::FontRole::CaptionBold11, t.textSecondary,
                           fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(L"Device"), { c2, y, c3 - SF(8), y + headH }, fluent::FontRole::CaptionBold11, t.textSecondary,
                           fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(L"Start → End"), { c3, y, c4 - SF(8), y + headH }, fluent::FontRole::CaptionBold11, t.textSecondary,
                           fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(L"Duration"), { c4, y, c5 - SF(8), y + headH }, fluent::FontRole::CaptionBold11, t.textSecondary,
                           fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(L"Outcome"), { c5, y, right - SF(16), y + headH }, fluent::FontRole::CaptionBold11, t.textSecondary,
                           fluent::Align::Left, true, false, rtl);
        g_surface.FillRect({ left + SF(14), y + headH, right - SF(14), y + headH + 1.0f }, t.divider);
        y += headH;

        if (sessions.empty()) {
            g_surface.DrawText(T(L"No charging sessions recorded yet. Plug in a device to record history."),
                               { left + SF(16), y, right - SF(16), y + rowH },
                               fluent::FontRole::Body13, t.textSecondary, fluent::Align::Center, true, false, rtl);
            y += rowH;
        } else {
            for (size_t i = 0; i < sessions.size(); ++i) {
                const auto& s = sessions[i];
                std::time_t tt = static_cast<std::time_t>(s.startTime);
                std::tm tmVal{};
                localtime_s(&tmVal, &tt);
                wchar_t dateBuf[64]{};
                wcsftime(dateBuf, 64, L"%Y-%m-%d %H:%M", &tmVal);
                const std::wstring levelStr = std::to_wstring(s.startPercent) + L"% → " + std::to_wstring(s.endPercent) +
                                              L"% (+" + std::to_wstring(s.endPercent - s.startPercent) + L"%)";
                const std::wstring durStr = std::to_wstring(s.durationMinutes) + L" min";
                const std::wstring outStr = s.completed ? T(L"Completed") : T(L"Interrupted");
                g_surface.DrawText(dateBuf, { c1, y, c2 - SF(8), y + rowH }, fluent::FontRole::Body13, t.textSecondary);
                g_surface.DrawText(s.deviceName, { c2, y, c3 - SF(8), y + rowH }, fluent::FontRole::BodyBold13, t.text);
                g_surface.DrawText(levelStr, { c3, y, c4 - SF(8), y + rowH }, fluent::FontRole::Body13, t.text);
                g_surface.DrawText(durStr, { c4, y, c5 - SF(8), y + rowH }, fluent::FontRole::Body13, t.textSecondary);
                if (s.completed) {
                    g_surface.DrawText(std::wstring(1, 0xE73E), { c5, y, c5 + SF(16), y + rowH },
                                       fluent::FontRole::Icon13, t.green, fluent::Align::Left, false, false, false);
                    g_surface.DrawText(outStr, { c5 + SF(18), y, right - SF(16), y + rowH },
                                       fluent::FontRole::BodyBold13, t.green, fluent::Align::Left, true, false, rtl);
                } else {
                    g_surface.DrawText(outStr, { c5, y, right - SF(16), y + rowH }, fluent::FontRole::BodyBold13, t.amber,
                                       fluent::Align::Left, true, false, rtl);
                }
                y += rowH;
                if (i + 1 < sessions.size()) g_surface.FillRect({ left + SF(14), y - 1.0f, right - SF(14), y }, t.divider);
            }
        }
        return static_cast<int>(y + static_cast<float>(g_scrollY[kTabDevices]) - static_cast<float>(area.top) + SF(20));
    }

    // ---- Subtab 0: Details & History Chart ----
    if (g_devices.empty()) {
        const fluent::Rect card{ left, y, right, y + SF(120) };
        g_surface.DrawCard(card, SF(12.0f), t);
        g_surface.DrawText(T(L"No device selected."), card, fluent::FontRole::Body13, t.textSecondary, fluent::Align::Center);
        return static_cast<int>(y + SF(140) + static_cast<float>(g_scrollY[kTabDevices]) - static_cast<float>(area.top));
    }

    // Clickable device selector pills
    {
        float px = left;
        const float ph = SF(32);
        for (size_t i = 0; i < g_devices.size(); ++i) {
            const auto& d = g_devices[i];
            const std::wstring lbl = d.name + (d.percent >= 0 ? L"  " + std::to_wstring(d.percent) + L"%" : L"");
            const float pw = std::min(SF(220), g_surface.MeasureTextWidth(lbl, fluent::FontRole::CaptionBold11) + SF(44));
            if (px + pw > right && px > left) {
                px = left;
                y += ph + SF(8);
            }
            const fluent::Rect pr{ px, y, px + pw, y + ph };
            const bool sel = (static_cast<int>(i) == g_selectedDeviceIndex);
            const bool hov = IsZoneHovered(ZoneKind::DevicePill, static_cast<int>(i));
            g_surface.FillRoundRect(pr, SF(8.0f), sel ? t.cardActive : (hov ? t.cardHover : t.control));
            g_surface.StrokeRoundRect(pr, SF(8.0f), sel ? t.accent : t.border, sel ? 1.5f : 1.0f);
            const fluent::Rect ic{ pr.left + SF(8), pr.top + SF(4), pr.left + SF(28), pr.bottom - SF(4) };
            g_surface.DrawVectorIcon(vector_icons::ForDevice(d.kind, d.via == L"Bluetooth"), ic, SF(14.0f),
                                     sel ? t.accent : DeviceBrandColor(d, t));
            g_surface.DrawText(lbl, { ic.right + SF(6), pr.top, pr.right - SF(8), pr.bottom },
                               sel ? fluent::FontRole::CaptionBold11 : fluent::FontRole::Caption11,
                               t.text, fluent::Align::Left, true, false, rtl);
            AddZone(pr, area, ZoneKind::DevicePill, static_cast<int>(i));
            px += pw + SF(8);
        }
        y += ph + SF(14);
    }

    if (g_selectedDeviceIndex < 0 || g_selectedDeviceIndex >= static_cast<int>(g_devices.size())) g_selectedDeviceIndex = 0;
    const auto& d = g_devices[g_selectedDeviceIndex];
    const fluent::Color brandCol = DeviceBrandColor(d, t);

    // Hero Card: Two-row clean layout (Top: identity + live %; Bottom: range filters + dynamic action buttons)
    {
        const fluent::Rect hero{ left, y, right, y + SF(116) };
        g_surface.DrawCard(hero, SF(12.0f), t);
        const fluent::Rect ic{ hero.left + SF(18), hero.top + SF(14), hero.left + SF(64), hero.top + SF(60) };
        g_surface.FillRoundRect(ic, SF(10.0f), fluent::WithAlpha(brandCol, 0.18f));
        g_surface.DrawVectorIcon(vector_icons::ForDevice(d.kind, d.via == L"Bluetooth"), ic, SF(24.0f), brandCol);

        std::wstring stStr;
        fluent::Color stCol;
        wchar_t stGlyph = 0;
        DeviceStatusBadge(d, t, stStr, stCol, stGlyph);
        g_surface.DrawText(d.name, { ic.right + SF(14), hero.top + SF(12), hero.right - SF(112), hero.top + SF(38) },
                           fluent::FontRole::Title18, t.text, fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(d.via) + L"  ·  " + KindToString(d.kind) + L"  ·  " + stStr,
                           { ic.right + SF(14), hero.top + SF(39), hero.right - SF(112), hero.top + SF(60) },
                           fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);

        const std::wstring pctStr = d.percent >= 0 ? (std::to_wstring(d.percent) + L"%") : L"—";
        g_surface.DrawText(pctStr, { hero.right - SF(108), hero.top + SF(12), hero.right - SF(18), hero.top + SF(54) },
                           fluent::FontRole::Display26, d.charging ? t.blue : (d.percent <= 20 && d.percent >= 0 ? t.red : t.text),
                           fluent::Align::Right, false, false, false);

        // Action row bottom: [24h][7d][30d] on left, [Export CSV...][Clear] dynamically sized on right
        const float rowTop = hero.top + SF(70);
        const float rowBot = rowTop + SF(32);
        const int daysOpts[3] = { 1, 7, 30 };
        const wchar_t* daysLbl[3] = { L"24h", L"7d", L"30d" };
        float lx = hero.left + SF(18);
        for (int idx = 0; idx < 3; ++idx) {
            const fluent::Rect dr{ lx, rowTop, lx + SF(48), rowBot };
            const bool act = (g_histDays == daysOpts[idx]);
            const bool hov = IsZoneHovered(ZoneKind::HistDays, daysOpts[idx]);
            const bool prs = IsZonePressed(ZoneKind::HistDays, daysOpts[idx]);
            g_surface.DrawPillButton(dr, SF(6.0f), daysLbl[idx], 0, act, hov, true, t, prs);
            AddZone(dr, area, ZoneKind::HistDays, daysOpts[idx]);
            lx = dr.right + SF(6);
        }

        const bool isDemo = battery_history::IsDemoMode();
        const std::wstring clrLbl = T(L"Clear");
        const std::wstring expLbl = T(L"Export CSV...");
        const float clrW = std::max(SF(82), g_surface.MeasureTextWidth(clrLbl, fluent::FontRole::Body13, g_dpi) + SF(42));
        const float expW = std::max(SF(118), g_surface.MeasureTextWidth(expLbl, fluent::FontRole::Body13, g_dpi) + SF(28));
        const fluent::Rect clrRc{ hero.right - SF(18) - clrW, rowTop, hero.right - SF(18), rowBot };
        const fluent::Rect expRc{ clrRc.left - SF(8) - expW, rowTop, clrRc.left - SF(8), rowBot };
        g_surface.DrawPillButton(clrRc, SF(6.0f), clrLbl, 0xE74D, false,
                                 IsZoneHovered(ZoneKind::ClearHistory), !isDemo, t,
                                 IsZonePressed(ZoneKind::ClearHistory));
        g_surface.DrawPillButton(expRc, SF(6.0f), expLbl, 0, false,
                                 IsZoneHovered(ZoneKind::ExportCsv), true, t,
                                 IsZonePressed(ZoneKind::ExportCsv));
        if (!isDemo) AddZone(clrRc, area, ZoneKind::ClearHistory);
        AddZone(expRc, area, ZoneKind::ExportCsv);
        y += SF(130);
    }

    const auto samples = battery_history::SamplesForDays(d.key, g_histDays);
    const auto stats = battery_history::Summarize(samples);

    // 5 KPI summary cards
    {
        const float gap = SF(10);
        const float kw = (right - left - 4.0f * gap) / 5.0f;
        const float kh = SF(66);
        std::wstring delta = L"—";
        fluent::Color dCol = t.text;
        if (stats.count >= 2) {
            const int diff = stats.last - stats.first;
            delta = (diff > 0 ? L"+" : L"") + std::to_wstring(diff) + L" " + T(L"pp");
            dCol = diff < 0 ? t.red : (diff > 0 ? t.green : t.text);
        }
        const wchar_t* titles[5] = { L"Latest", L"Lowest", L"Highest", L"Change", L"Readings" };
        const std::wstring vals[5] = {
            stats.count ? std::to_wstring(stats.last) + L"%" : L"—",
            stats.count ? std::to_wstring(stats.lowest) + L"%" : L"—",
            stats.count ? std::to_wstring(stats.highest) + L"%" : L"—",
            delta,
            std::to_wstring(stats.count),
        };
        for (int i = 0; i < 5; ++i) {
            const fluent::Rect kr{ left + i * (kw + gap), y, left + i * (kw + gap) + kw, y + kh };
            g_surface.DrawCard(kr, SF(10.0f), t);
            g_surface.DrawText(T(titles[i]), { kr.left + SF(12), kr.top + SF(8), kr.right - SF(12), kr.top + SF(26) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            g_surface.DrawText(vals[i], { kr.left + SF(12), kr.top + SF(28), kr.right - SF(12), kr.bottom - SF(8) },
                               fluent::FontRole::Subtitle15, i == 3 ? dCol : (i == 0 ? t.blue : t.text),
                               fluent::Align::Left, true, false, false);
        }
        y += kh + SF(12);
    }

    // Full-width Anti-Aliased Battery History Area Chart + Accessible Legend + Interactive Hover Tooltip
    {
        const float chartH = SF(224);
        const fluent::Rect card{ left, y, right, y + chartH };
        g_surface.DrawCard(card, SF(12.0f), t);

        // Accessible Legend with color dot + icon + label (not relying on color alone)
        {
            const float ly = card.top + SF(11);
            const std::wstring disLbl = T(L"Discharging");
            const std::wstring chgLbl = T(L"Charging / Increase");
            float lx = card.left + SF(16);
            g_surface.FillRoundRect({ lx, ly + SF(5), lx + SF(8), ly + SF(13) }, SF(4.0f), t.blue);
            lx += SF(14);
            const float disW = g_surface.MeasureTextWidth(disLbl, fluent::FontRole::Caption11, g_dpi) + SF(4);
            g_surface.DrawText(disLbl, { lx, ly, lx + disW, ly + SF(18) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            lx += disW + SF(18);
            g_surface.FillRoundRect({ lx, ly + SF(5), lx + SF(8), ly + SF(13) }, SF(4.0f), t.green);
            lx += SF(12);
            g_surface.DrawText(std::wstring(1, 0xE945), { lx, ly, lx + SF(14), ly + SF(18) },
                               fluent::FontRole::Icon13, t.green, fluent::Align::Center, false, false, false);
            lx += SF(16);
            g_surface.DrawText(chgLbl, { lx, ly, card.right - SF(16), ly + SF(18) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
        }

        const fluent::Rect plot{ card.left + SF(46), card.top + SF(38), card.right - SF(18), card.bottom - SF(30) };
        g_surface.FillRoundRect(plot, SF(8.0f), t.chartBg);
        for (int g = 0; g <= 4; ++g) {
            const float gy = plot.top + plot.Height() * static_cast<float>(g) / 4.0f;
            g_surface.FillRect({ plot.left, gy, plot.right, gy + 1.0f }, t.divider);
            if (g == 0 || g == 2 || g == 4) {
                g_surface.DrawText(std::to_wstring(100 - g * 25) + L"%",
                                   { card.left + SF(8), gy - SF(9), plot.left - SF(6), gy + SF(9) },
                                   fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Right, false, false, false);
            }
        }

        const fluent::Rect innerPlot{ plot.left + SF(2), plot.top + SF(6), plot.right - SF(2), plot.bottom - SF(4) };
        const int64_t span = static_cast<int64_t>(g_histDays) * 86400;
        const int64_t since = now - span;
        if (samples.size() >= 2 && span > 0) {
            g_chartPlotRc = fluent::ToRECT(plot);
            g_chartScreenPts.clear();
            g_chartScreenPts.reserve(samples.size());

            std::vector<fluent::ChartSegment> segs;
            fluent::ChartSegment cur;
            cur.color = samples[0].charging ? t.green : t.blue;
            for (size_t i = 0; i < samples.size(); ++i) {
                const auto& s = samples[i];
                const float nx = std::clamp(static_cast<float>(s.timestamp - since) / static_cast<float>(span), 0.0f, 1.0f);
                const float ny = static_cast<float>(std::clamp(s.percent, 0, 100)) / 100.0f;
                const fluent::ChartPoint pt{ nx, ny };
                const float sx = innerPlot.left + nx * innerPlot.Width();
                const float sy = innerPlot.bottom - ny * innerPlot.Height();
                g_chartScreenPts.push_back({ sx, sy, s.percent, s.timestamp, s.charging });

                const bool inc = (i > 0 && (s.charging || s.percent > samples[i - 1].percent));
                const fluent::Color segCol = inc ? t.green : t.blue;
                const bool largeGap = (i > 0 && (s.timestamp - samples[i - 1].timestamp) > 6 * 3600);
                if (largeGap && !cur.pts.empty()) {
                    if (cur.pts.size() >= 2) segs.push_back(std::move(cur));
                    cur = fluent::ChartSegment{};
                    cur.color = segCol;
                } else if (!cur.pts.empty() && fluent::PackColor(segCol) != fluent::PackColor(cur.color)) {
                    const fluent::ChartPoint bridge = cur.pts.back();
                    if (cur.pts.size() >= 2) segs.push_back(std::move(cur));
                    cur = fluent::ChartSegment{};
                    cur.color = segCol;
                    cur.pts.push_back(bridge);
                }
                cur.pts.push_back(pt);
            }
            if (cur.pts.size() >= 2) segs.push_back(std::move(cur));
            g_surface.DrawChartSegments(innerPlot, segs, SF(2.2f), 0.22f);

            // Interactive Hover Crosshair & Value Tooltip
            if (g_chartHovering && !g_chartScreenPts.empty() && PtInRect(&g_chartPlotRc, g_chartMousePt)) {
                size_t bestIdx = 0;
                float bestDx = std::abs(g_chartScreenPts[0].sx - static_cast<float>(g_chartMousePt.x));
                for (size_t i = 1; i < g_chartScreenPts.size(); ++i) {
                    const float dx = std::abs(g_chartScreenPts[i].sx - static_cast<float>(g_chartMousePt.x));
                    if (dx < bestDx) {
                        bestDx = dx;
                        bestIdx = i;
                    }
                }
                const auto& best = g_chartScreenPts[bestIdx];
                const fluent::Color ptCol = best.charging ? t.green : t.blue;
                g_surface.FillRect({ best.sx, plot.top + SF(2), best.sx + 1.0f, plot.bottom - SF(2) }, t.borderStrong);
                g_surface.FillRoundRect({ best.sx - SF(6), best.sy - SF(6), best.sx + SF(6), best.sy + SF(6) },
                                        SF(6.0f), fluent::WithAlpha(t.editBg, 0.94f));
                g_surface.FillRoundRect({ best.sx - SF(3.5f), best.sy - SF(3.5f), best.sx + SF(3.5f), best.sy + SF(3.5f) },
                                        SF(3.5f), ptCol);

                std::time_t tt = static_cast<std::time_t>(best.timestamp);
                std::tm tmVal{};
                localtime_s(&tmVal, &tt);
                wchar_t timeBuf[32]{};
                wcsftime(timeBuf, 32, g_histDays <= 1 ? L"%H:%M" : L"%d.%m %H:%M", &tmVal);
                const std::wstring tipText = std::to_wstring(best.percent) + L"%  ·  " + timeBuf;
                const float tw = g_surface.MeasureTextWidth(tipText, fluent::FontRole::CaptionBold11, g_dpi) + SF(18);
                const float th = SF(24);
                const float tx = std::clamp(best.sx - tw * 0.5f, plot.left + SF(6), plot.right - SF(6) - tw);
                float ty = best.sy - th - SF(10);
                if (ty < plot.top + SF(4)) ty = std::min(plot.bottom - th - SF(4), best.sy + SF(10));
                const fluent::Rect tipRc{ tx, ty, tx + tw, ty + th };
                g_surface.FillRoundRect(tipRc, SF(6.0f), fluent::WithAlpha(t.cardActive, 0.94f));
                g_surface.StrokeRoundRect(tipRc, SF(6.0f), t.borderStrong, 1.0f);
                g_surface.DrawText(tipText, tipRc, fluent::FontRole::CaptionBold11, t.text, fluent::Align::Center);
            }
        } else {
            g_surface.DrawText(T(L"No readings in this period"), plot, fluent::FontRole::Body13,
                               t.textSecondary, fluent::Align::Center, false, false, rtl);
        }

        const std::wstring startLbl = g_histDays == 1 ? std::wstring(T(L"24h ago"))
                                                      : TF(L"{days} days ago", { { L"days", std::to_wstring(g_histDays) } });
        g_surface.DrawText(startLbl, { plot.left, plot.bottom + SF(4), plot.left + SF(160), card.bottom - SF(4) },
                           fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
        g_surface.DrawText(T(L"Now"), { plot.right - SF(80), plot.bottom + SF(4), plot.right, card.bottom - SF(4) },
                           fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Right, true, false, rtl);
        y += chartH + SF(14);
    }

    // Two-column Analytics & Charging Log cards
    {
        const auto allSamples = g_store.For(d.key, now - 86400 * 30, now);
        const auto drain = battery_intelligence::CalculateDrainRate(d.key, d.name, allSamples, d.percent, d.charging, now);
        const auto fullRun = battery_intelligence::EstimateFullChargeRuntime(d.key, allSamples, now);
        const auto health = battery_intelligence::GetBatteryHealth(d.key, d);
        const auto wear = battery_history::WearFor(d.key);
        const auto chgList = battery_intelligence::GetChargingHistory(d.key);

        const float gap = SF(14);
        const float colW = (right - left - gap) * 0.5f;
        const float rX = left + colW + gap;
        float ly = y;
        float ry = y;

        // Left 1: Battery Drain Rate
        {
            const fluent::Rect card{ left, ly, left + colW, ly + SF(116) };
            g_surface.DrawCard(card, SF(12.0f), t);
            g_surface.DrawText(T(L"Battery Drain Rate"), { card.left + SF(16), card.top + SF(10), card.right - SF(16), card.top + SF(30) },
                               fluent::FontRole::CaptionBold11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            if (drain.hasData) {
                g_surface.DrawText(drain.rateLabel, { card.left + SF(16), card.top + SF(34), card.right - SF(16), card.top + SF(60) },
                                   fluent::FontRole::Title18, t.blue, fluent::Align::Left, true, false, false);
                g_surface.DrawText(drain.summaryMessage, { card.left + SF(16), card.top + SF(64), card.right - SF(16), card.bottom - SF(8) },
                                   fluent::FontRole::Caption11, t.text, fluent::Align::Left, false, true, rtl);
            } else {
                const std::wstring msg = drain.statusReason.empty() ? std::wstring(T(L"Insufficient reliable history.")) : drain.statusReason;
                g_surface.DrawText(msg, { card.left + SF(16), card.top + SF(38), card.right - SF(16), card.bottom - SF(10) },
                                   fluent::FontRole::Body13, t.textSecondary, fluent::Align::Left, false, true, rtl);
            }
            ly += SF(128);
        }

        // Left 2: Runtime, Hardware Health & Long-Term Wear
        {
            const fluent::Rect card{ left, ly, left + colW, ly + SF(164) };
            g_surface.DrawCard(card, SF(12.0f), t);
            g_surface.DrawText(T(L"Full-Charge Runtime & Battery Health"),
                               { card.left + SF(16), card.top + SF(10), card.right - SF(16), card.top + SF(30) },
                               fluent::FontRole::CaptionBold11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            const std::wstring runStr = fullRun.hasEstimate
                ? fullRun.displayLabel
                : TF(L"Estimated full-charge runtime: {runtime}", { { L"runtime", T(L"Collecting data") } });
            g_surface.DrawText(runStr, { card.left + SF(16), card.top + SF(34), card.right - SF(16), card.top + SF(56) },
                               fluent::FontRole::BodyBold13, t.text, fluent::Align::Left, true, false, rtl);
            if (fullRun.hasEstimate) {
                g_surface.DrawText(fullRun.recentLabel + L"  ·  " + fullRun.averageLabel,
                                   { card.left + SF(16), card.top + SF(56), card.right - SF(16), card.top + SF(76) },
                                   fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            }

            std::wstring healthStr = TF(L"Battery Health: {status}", { { L"status", health.displayText } });
            if (health.supported && health.designCapacityMwh > 0) {
                healthStr += L" " + TF(L"({full}/{design} mWh)", {
                    { L"full", std::to_wstring(health.fullChargeCapacityMwh) },
                    { L"design", std::to_wstring(health.designCapacityMwh) },
                });
            }
            g_surface.DrawText(healthStr, { card.left + SF(16), card.top + SF(82), card.right - SF(16), card.top + SF(104) },
                               fluent::FontRole::Body13, health.supported ? t.green : t.textSecondary, fluent::Align::Left, true, false, rtl);

            const std::wstring wearStr = wear.state == battery_history::WearState::Ready
                ? TF(L"Full charge lasted about {early} h in the first month, about {recent} h recently ({change}).", {
                    { L"early", std::to_wstring(wear.earlyHours) },
                    { L"recent", std::to_wstring(wear.recentHours) },
                    { L"change", battery_history::FormatChangePercent(wear.changePercent) } })
                : TF(L"Requires at least {count} full discharge cycles (95% to 20%).",
                     { { L"count", std::to_wstring(battery_history::kMinCyclesForTrend) } });
            g_surface.DrawText(wearStr, { card.left + SF(16), card.top + SF(108), card.right - SF(16), card.bottom - SF(10) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, false, true, rtl);
            ly += SF(176);
        }

        // Right 1: Recent Charging Sessions
        {
            const fluent::Rect card{ rX, ry, right, ry + SF(182) };
            g_surface.DrawCard(card, SF(12.0f), t);
            g_surface.DrawText(T(L"Recent Charging Sessions"),
                               { card.left + SF(16), card.top + SF(10), card.right - SF(16), card.top + SF(30) },
                               fluent::FontRole::CaptionBold11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            float cy = card.top + SF(38);
            if (chgList.empty()) {
                g_surface.DrawText(T(L"No charging sessions recorded yet."),
                                   { card.left + SF(16), cy, card.right - SF(16), cy + SF(28) },
                                   fluent::FontRole::Body13, t.textSecondary, fluent::Align::Left, true, false, rtl);
            } else {
                const size_t n = std::min<size_t>(chgList.size(), 5);
                for (size_t i = 0; i < n; ++i) {
                    const auto& s = chgList[i];
                    std::time_t tt = static_cast<std::time_t>(s.startTime);
                    std::tm tmVal{};
                    localtime_s(&tmVal, &tt);
                    wchar_t dateBuf[32]{};
                    wcsftime(dateBuf, 32, L"%b %d", &tmVal);
                    const std::wstring range = std::to_wstring(s.startPercent) + L"% → " + std::to_wstring(s.endPercent) + L"%";
                    const std::wstring dur = std::to_wstring(s.durationMinutes) + L"m";
                    const std::wstring st = s.completed ? T(L"Completed") : T(L"Interrupted");
                    g_surface.DrawText(dateBuf, { card.left + SF(16), cy, card.left + SF(84), cy + SF(24) }, fluent::FontRole::Caption11, t.textSecondary);
                    g_surface.DrawText(range, { card.left + SF(86), cy, card.left + SF(184), cy + SF(24) }, fluent::FontRole::Body13, t.text);
                    g_surface.DrawText(dur, { card.left + SF(188), cy, card.left + SF(248), cy + SF(24) }, fluent::FontRole::Caption11, t.textSecondary);
                    g_surface.DrawText(st, { card.left + SF(250), cy, card.right - SF(16), cy + SF(24) },
                                       fluent::FontRole::CaptionBold11, s.completed ? t.green : t.amber, fluent::Align::Right);
                    cy += SF(26);
                }
            }
            ry += SF(194);
        }

        // Right 2: Independent Battery Components when applicable
        if (!d.batteries.empty()) {
            const float h = SF(44) + static_cast<float>(d.batteries.size()) * SF(24);
            const fluent::Rect card{ rX, ry, right, ry + h };
            g_surface.DrawCard(card, SF(12.0f), t);
            g_surface.DrawText(T(L"Independent Battery Components"),
                               { card.left + SF(16), card.top + SF(10), card.right - SF(16), card.top + SF(30) },
                               fluent::FontRole::CaptionBold11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            float cy = card.top + SF(34);
            for (const auto& b : d.batteries) {
                const std::wstring line = b.name + L": " + (b.percent >= 0 ? std::to_wstring(b.percent) + L"%" : L"—") +
                                          (b.charging ? L"  (" + std::wstring(T(L"Charging")) + L")" : L"");
                g_surface.DrawText(line, { card.left + SF(16), cy, card.right - SF(16), cy + SF(22) },
                                   fluent::FontRole::Body13, t.text, fluent::Align::Left, true, false, rtl);
                cy += SF(24);
            }
            ry += h + SF(12);
        }

        y = std::max(ly, ry);
    }

    return static_cast<int>(y + static_cast<float>(g_scrollY[kTabDevices]) - static_cast<float>(area.top) + SF(16));
}

int PaintSystemVitals(const RECT& area, const fluent::Theme& t) {
    const bool rtl = i18n::Rtl();
    const float pad = SF(kPad);
    const float left = static_cast<float>(area.left) + pad;
    const float right = static_cast<float>(area.right) - pad;
    float y = static_cast<float>(area.top) + pad - static_cast<float>(g_scrollY[kTabVitals]);

    const std::wstring subNames[2] = { T(L"Live Monitor"), T(L"Taskbar & Options") };
    y = PaintTabHeaderWithSegments(T(L"System Vitals"), subNames, 2, g_vitalsSubTab,
                                   ZoneKind::VitalsSubTab, area, t, left, right, y, rtl);

    if (g_vitalsSubTab == 1) {
        if (g_settingsLoaded) {
            const float maxW = std::min(right - left, SF(860.0f));
            y += static_cast<float>(PaintSettingsRowsBlock(g_settings.tabs[static_cast<int>(panel::Tab::System)],
                                                           area, t, left, left + maxW, y));
        }
        return static_cast<int>(y + static_cast<float>(g_scrollY[kTabVitals]) - static_cast<float>(area.top) + SF(20));
    }

    const float gap = SF(14);
    const float cardW = (right - left - gap) * 0.5f;
    const float cardH = SF(172);
    const int rowsCount = g_vitals.batPresent ? 3 : 2;

    auto drawVitalCard = [&](int idx, vector_icons::VectorIcon icon, const std::wstring& title,
                             const std::wstring& subtitle, const std::wstring& valueStr,
                             const std::wstring& detailStr, int barPct, fluent::Color acc,
                             const std::vector<int>& hist, int maxVal, ZoneKind action = ZoneKind::None,
                             const std::wstring& actionLabel = L"", bool actionBusy = false) {
        const int col = idx % 2, row = idx / 2;
        const float cx = left + col * (cardW + gap);
        const float cy = y + row * (cardH + gap);
        const fluent::Rect card{ cx, cy, cx + cardW, cy + cardH };
        g_surface.DrawCard(card, SF(12.0f), t);

        const float iL = card.left + SF(16);
        const float iR = card.right - SF(16);
        const fluent::Rect ic{ iL, card.top + SF(14), iL + SF(34), card.top + SF(48) };
        g_surface.FillRoundRect(ic, SF(8.0f), fluent::WithAlpha(acc, 0.16f));
        g_surface.DrawVectorIcon(icon, ic, SF(18.0f), acc);

        g_surface.DrawText(title, { ic.right + SF(10), card.top + SF(12), iR - SF(120), card.top + SF(30) },
                           fluent::FontRole::BodyBold13, t.text, fluent::Align::Left, true, false, rtl);
        if (!subtitle.empty()) {
            g_surface.DrawText(subtitle, { ic.right + SF(10), card.top + SF(30), iR - SF(110), card.top + SF(46) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
        }
        g_surface.DrawText(valueStr, { iR - SF(140), card.top + SF(12), iR, card.top + SF(46) },
                           fluent::FontRole::Title18, acc, fluent::Align::Right, true, false, false);

        float dy = card.top + SF(54);
        if (action != ZoneKind::None) {
            const fluent::Rect btn{ iR - SF(134), dy - SF(2), iR, dy + SF(26) };
            g_surface.DrawPillButton(btn, SF(6.0f), actionLabel,
                                     0, !actionBusy, IsZoneHovered(action), !actionBusy, t,
                                     IsZonePressed(action));
            if (!actionBusy) AddZone(btn, area, action);
            g_surface.DrawText(detailStr, { iL, dy, btn.left - SF(8), dy + SF(22) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            dy += SF(30);
        } else {
            g_surface.DrawText(detailStr, { iL, dy, iR, dy + SF(20) },
                               fluent::FontRole::Caption11, t.textSecondary, fluent::Align::Left, true, false, rtl);
            dy += SF(24);
        }

        if (barPct >= 0) {
            g_surface.DrawProgressBar({ iL, dy, iR, dy + SF(6) },
                                      static_cast<float>(std::clamp(barPct, 0, 100)) / 100.0f, acc, t.border);
            dy += SF(12);
        }

        const fluent::Rect plot{ iL, dy, iR, card.bottom - SF(12) };
        if (plot.Height() >= SF(22)) {
            g_surface.FillRoundRect(plot, SF(8.0f), t.chartBg);
            const auto pts = IntSeriesToChartPoints(hist, maxVal);
            if (pts.size() >= 2) {
                g_surface.DrawAreaChart({ plot.left + SF(4), plot.top + SF(4), plot.right - SF(4), plot.bottom - SF(4) },
                                        pts, acc, SF(1.8f), 0.24f);
            } else {
                g_surface.DrawText(T(L"Collecting data"), plot, fluent::FontRole::Caption11,
                                   t.textSecondary, fluent::Align::Center, true, false, rtl);
            }
        }
    };

    // 0: CPU
    {
        const std::wstring val = g_vitals.cpuPct >= 0 ? (std::to_wstring(g_vitals.cpuPct) + L"%") : L"-";
        std::wstring det;
        if (g_vitals.cpuTempC >= 0) det += std::to_wstring(g_vitals.cpuTempC) + L" °C";
        if (g_vitals.cpuWatts >= 0) det += (det.empty() ? L"" : L"  ·  ") + std::to_wstring(g_vitals.cpuWatts) + L" W";
        if (det.empty()) det = T(L"CPU");
        const fluent::Color col = g_vitals.cpuTempC >= 90 ? t.red : g_vitals.cpuTempC >= 80 ? t.amber : t.blue;
        drawVitalCard(0, vector_icons::VectorIcon::Cpu, T(L"CPU"), L"", val, det, g_vitals.cpuPct, col, g_vitals.cpuHist, 100);
    }

    // 1: RAM
    {
        wchar_t gb[64]{};
        if (g_vitals.ramTotalGb > 0.0) swprintf(gb, 64, L"%.1f / %.1f GB", g_vitals.ramUsedGb, g_vitals.ramTotalGb);
        const std::wstring val = g_vitals.ramPct >= 0 ? (std::to_wstring(g_vitals.ramPct) + L"%") : L"-";
        drawVitalCard(1, vector_icons::VectorIcon::Ram, T(L"RAM usage"), L"", val, gb[0] ? gb : L"-",
                      g_vitals.ramPct, t.purple, g_vitals.ramHist, 100, ZoneKind::CleanRam,
                      g_vitals.ramCleaning ? T(L"Cleaning...") : T(L"Clean RAM"), g_vitals.ramCleaning);
    }

    // 2: GPU & VRAM
    {
        const std::wstring val = !g_vitals.gpuAvailable ? T(L"Reading unavailable")
                               : (g_vitals.gpuPct >= 0 ? std::to_wstring(g_vitals.gpuPct) + L"%" : L"-");
        std::wstring det;
        if (g_vitals.gpuTempC >= 0) det += std::to_wstring(g_vitals.gpuTempC) + L" °C";
        if (g_vitals.gpuWatts >= 0) det += (det.empty() ? L"" : L" · ") + std::to_wstring(g_vitals.gpuWatts) + L" W";
        if (g_vitals.gpuClockMhz >= 0) {
            const std::wstring clks = std::to_wstring(g_vitals.gpuClockMhz) +
                                      (g_vitals.vramClockMhz >= 0 ? L"/" + std::to_wstring(g_vitals.vramClockMhz) : L"") + L" MHz";
            det += (det.empty() ? L"" : L" · ") + clks;
        }
        if (g_vitals.vramPct >= 0) {
            wchar_t vr[48]{};
            swprintf(vr, 48, L"VRAM %d%% (%.1f/%.1f GB)", g_vitals.vramPct, g_vitals.vramUsedGb, g_vitals.vramTotalGb);
            det += (det.empty() ? L"" : L" · ") + std::wstring(vr);
        }
        const fluent::Color col = g_vitals.gpuTempC >= 90 ? t.red : g_vitals.gpuTempC >= 80 ? t.amber : t.green;
        drawVitalCard(2, vector_icons::VectorIcon::Gpu, L"GPU", g_vitals.gpuName, val, det.empty() ? L"-" : det,
                      g_vitals.gpuPct, col, g_vitals.gpuHist, 100);
    }

    // 3: Storage
    {
        const std::wstring title = !g_vitals.diskDrive.empty()
                                     ? (std::wstring(T(L"Storage")) + L" (" + g_vitals.diskDrive + L")")
                                     : std::wstring(T(L"Storage"));
        std::wstring val;
        if (g_vitals.diskPct >= 0) val = std::to_wstring(g_vitals.diskPct) + L"%";
        if (g_vitals.diskTempC >= 0) val += (val.empty() ? L"" : L"  ·  ") + std::to_wstring(g_vitals.diskTempC) + L" °C";
        if (val.empty()) val = L"-";
        wchar_t rw[64]{};
        swprintf(rw, 64, L"R: %.1f · W: %.1f MB/s", g_vitals.diskReadMBs, g_vitals.diskWriteMBs);
        std::wstring det = rw;
        if (g_vitals.diskTotalGb > 0.0) {
            wchar_t cap[48]{};
            if (g_vitals.diskTotalGb >= 1024.0)
                swprintf(cap, 48, L"  ·  %.0f / %.1f TB free", g_vitals.diskFreeGb, g_vitals.diskTotalGb / 1024.0);
            else
                swprintf(cap, 48, L"  ·  %.0f / %.0f GB free", g_vitals.diskFreeGb, g_vitals.diskTotalGb);
            det += cap;
        }
        const fluent::Color col = g_vitals.diskTempC >= 75 ? t.red : g_vitals.diskTempC >= 65 ? t.amber : t.blue;
        const int bar = g_vitals.diskPct >= 0 ? g_vitals.diskPct : std::clamp(g_vitals.diskTempC, 0, 100);
        drawVitalCard(3, vector_icons::VectorIcon::Disk, title, g_vitals.diskName, val, det, bar, col, g_vitals.diskHist, 100);
    }

    // 4: Network
    {
        const std::wstring val = g_vitals.netAvailable && !g_vitals.netDownFull.empty()
                                     ? (L"↓ " + g_vitals.netDownFull + L"  ↑ " + g_vitals.netUpFull)
                                     : L"-";
        std::wstring det;
        if (g_vitals.netTestDone) det = L"↓ " + g_vitals.netTestDown + L"  ·  ↑ " + g_vitals.netTestUp;
        else if (g_vitals.netTesting) det = T(L"Running speed test...");
        else if (g_vitals.netTestFailed) det = T(L"Failed");
        else det = T(L"Network");
        int peak = 100;
        for (int v : g_vitals.netHist) peak = std::max(peak, v);
        drawVitalCard(4, vector_icons::VectorIcon::Network, T(L"Network"), L"", val, det,
                      -1, t.blue, g_vitals.netHist, std::max(100, peak * 5 / 4), ZoneKind::SpeedTest,
                      g_vitals.netTesting ? T(L"Testing...") : T(L"Run speed test"), g_vitals.netTesting);
    }

    // 5: Laptop Battery
    if (g_vitals.batPresent) {
        const std::wstring val = g_vitals.batPct >= 0 ? (std::to_wstring(g_vitals.batPct) + L"%") : L"-";
        const std::wstring state = g_vitals.batCharging ? T(L"Charging")
                                 : g_vitals.batAcOnline ? T(L"Plugged in") : T(L"On battery");
        std::wstring det;
        if (g_vitals.batHasWatts) det = g_vitals.batWattsText;
        if (!g_vitals.batRemainingText.empty()) {
            det += (det.empty() ? L"" : L"  ·  ") + TF(L"Remaining: {time}", { { L"time", g_vitals.batRemainingText } });
        }
        if (g_vitals.batMaxMwh > 0) {
            wchar_t mwh[48]{};
            swprintf(mwh, 48, L"%.1f / %.1f Wh", g_vitals.batRemainingMwh / 1000.0, g_vitals.batMaxMwh / 1000.0);
            det += (det.empty() ? L"" : L"  ·  ") + std::wstring(mwh);
        }
        const fluent::Color col = g_vitals.batCharging ? t.blue
                                : g_vitals.batPct <= 15 ? t.red
                                : g_vitals.batPct <= 30 ? t.amber : t.green;
        drawVitalCard(5, vector_icons::VectorIcon::LaptopBattery, T(L"Laptop battery"), state,
                      val, det.empty() ? state : det, g_vitals.batPct, col, g_vitals.batHist, 100);
    }

    y += static_cast<float>(rowsCount) * (cardH + gap) + SF(10);

    return static_cast<int>(y + static_cast<float>(g_scrollY[kTabVitals]) - static_cast<float>(area.top) + SF(16));
}

int PaintAppearanceTab(const RECT& area, const fluent::Theme& t) {
    const bool rtl = i18n::Rtl();
    const float pad = SF(kPad);
    const float left = static_cast<float>(area.left) + pad;
    const float maxW = std::min(static_cast<float>(area.right - area.left) - 2.0f * pad, SF(860.0f));
    const float right = left + maxW;
    float y = static_cast<float>(area.top) + pad - static_cast<float>(g_scrollY[kTabAppearance]);

    g_surface.DrawText(T(L"Appearance"), { left, y, right, y + SF(28) },
                       fluent::FontRole::Title18, t.text, fluent::Align::Left, true, false, rtl);
    y += SF(40);

    // Live Taskbar Strip Preview Card
    PreviewState pv;
    if (g_host.buildPreview) g_host.buildPreview(pv);
    {
        const float boxH = SF(96);
        const fluent::Rect card{ left, y, right, y + boxH };
        g_surface.DrawCard(card, SF(12.0f), t);
        g_surface.DrawText(T(L"Live taskbar preview"), { card.left + SF(16), card.top + SF(8), card.right - SF(16), card.top + SF(26) },
                           fluent::FontRole::CaptionBold11, t.textSecondary, fluent::Align::Left, true, false, rtl);

        const fluent::Rect tb{ card.left + SF(16), card.top + SF(32), card.right - SF(16), card.bottom - SF(14) };
        const fluent::Color tbFill = pv.light ? fluent::Rgba(238, 241, 246) : fluent::Rgba(20, 22, 26);
        const fluent::Color tbFg = pv.light ? fluent::Rgba(27, 27, 27) : fluent::Rgba(242, 242, 242);
        const fluent::Color tbSub = pv.light ? fluent::Rgba(96, 96, 96) : fluent::Rgba(170, 170, 170);
        g_surface.FillRoundRect(tb, SF(8.0f), tbFill);
        g_surface.StrokeRoundRect(tb, SF(8.0f), t.border, 1.0f);

        // Real local clock & tray divider on right of preview taskbar
        const float clockW = SF(74);
        SYSTEMTIME ltime{};
        GetLocalTime(&ltime);
        wchar_t clockBuf[32]{};
        swprintf(clockBuf, 32, L"%02u:%02u\n%02u.%02u.%04u",
                 ltime.wHour, ltime.wMinute, ltime.wDay, ltime.wMonth, ltime.wYear);
        g_surface.DrawText(clockBuf, { tb.right - clockW - SF(8), tb.top + SF(4), tb.right - SF(8), tb.bottom - SF(4) },
                           fluent::FontRole::Caption11, tbFg, fluent::Align::Right, false, true, false);
        g_surface.FillRect({ tb.right - clockW - SF(14), tb.top + SF(10), tb.right - clockW - SF(13), tb.bottom - SF(10) }, t.divider);

        float cx = tb.right - clockW - SF(24);
        const float cy = (tb.top + tb.bottom) * 0.5f;
        if (pv.twoRows && !pv.items.empty()) {
            const float rowH = (tb.Height() - SF(8)) * 0.5f;
            const size_t n = pv.items.size();
            const size_t cols = (n + 1) / 2;
            for (size_t c = cols; c-- > 0;) {
                float colW = SF(56);
                std::wstring rowTxts[2];
                for (int r = 0; r < 2; ++r) {
                    const size_t idx = c * 2 + static_cast<size_t>(r);
                    if (idx >= n) continue;
                    const auto& it = pv.items[idx];
                    rowTxts[r] = it.text;
                    if (rowTxts[r].empty() && it.percent >= 0) {
                        rowTxts[r] = std::to_wstring(it.percent) + (pv.showPercentSign ? L"%" : L"");
                    }
                    if (rowTxts[r].empty()) rowTxts[r] = L"?";
                    colW = std::max(colW, SF(24) + g_surface.MeasureTextWidth(rowTxts[r], fluent::FontRole::Caption11, g_dpi) + SF(10));
                }
                if (cx - colW < tb.left + SF(12)) break;
                for (int r = 0; r < 2; ++r) {
                    const size_t idx = c * 2 + static_cast<size_t>(r);
                    if (idx >= n) continue;
                    const auto& it = pv.items[idx];
                    const float ry = tb.top + SF(4) + static_cast<float>(r) * rowH;
                    const fluent::Rect cell{ cx - colW, ry, cx, ry + rowH };
                    fluent::Color acCol = tbFg;
                    if (it.accent != Accent::None && ((it.isVital && pv.systemColors) || (!it.isVital && pv.brandColors))) {
                        const BrandColor bc = AccentColor(it.accent, pv.light);
                        acCol = fluent::Rgba(bc.r, bc.g, bc.b);
                    }
                    const fluent::Color statusCol = it.charging ? t.blue : (it.low ? t.red : acCol);
                    const vector_icons::VectorIcon vi = it.vectorIcon != vector_icons::VectorIcon::None
                        ? it.vectorIcon : vector_icons::ForDevice(it.kind, it.bluetooth);
                    const fluent::Rect ic{ cell.left + SF(2), cell.top + SF(2), cell.left + SF(18), cell.bottom - SF(2) };
                    g_surface.DrawVectorIcon(vi, ic, SF(12), statusCol);
                    g_surface.DrawText(rowTxts[r], { ic.right + SF(4), cell.top, cell.right - SF(4), cell.bottom },
                                       fluent::FontRole::Caption11, it.dim ? tbSub : tbFg,
                                       fluent::Align::Left, true, false, false);
                }
                cx -= colW + SF(8);
            }
        } else {
            for (size_t i = pv.items.size(); i-- > 0;) {
                const auto& it = pv.items[i];
                std::wstring txt = it.text;
                if (txt.empty() && it.percent >= 0) {
                    txt = std::to_wstring(it.percent) + (pv.showPercentSign ? L"%" : L"");
                }
                if (txt.empty()) txt = L"?";

                fluent::Color acCol = tbFg;
                if (it.accent != Accent::None && ((it.isVital && pv.systemColors) || (!it.isVital && pv.brandColors))) {
                    const BrandColor bc = AccentColor(it.accent, pv.light);
                    acCol = fluent::Rgba(bc.r, bc.g, bc.b);
                }
                const fluent::Color statusCol = it.charging ? t.blue : (it.low ? t.red : acCol);

                if (pv.stacked) {
                    const float iw = std::max(SF(38), g_surface.MeasureTextWidth(txt, fluent::FontRole::Caption11, g_dpi) + SF(12));
                    const fluent::Rect chip{ cx - iw, tb.top + SF(4), cx, tb.bottom - SF(4) };
                    if (chip.left < tb.left + SF(12)) break;
                    const vector_icons::VectorIcon vi = it.vectorIcon != vector_icons::VectorIcon::None
                        ? it.vectorIcon : vector_icons::ForDevice(it.kind, it.bluetooth);
                    g_surface.DrawVectorIcon(vi, { chip.left, chip.top + SF(2), chip.right, chip.top + SF(22) }, SF(15), statusCol);
                    g_surface.DrawText(txt, { chip.left, chip.top + SF(20), chip.right, chip.bottom - SF(2) },
                                       fluent::FontRole::Caption11, it.dim ? tbSub : tbFg, fluent::Align::Center, true, false, false);
                    cx = chip.left - SF(8);
                } else {
                    const float tw = g_surface.MeasureTextWidth(txt, fluent::FontRole::Body13, g_dpi);
                    const float chipW = SF(28) + tw + SF(12);
                    const fluent::Rect chip{ cx - chipW, cy - SF(16), cx, cy + SF(16) };
                    if (chip.left < tb.left + SF(12)) break;
                    const fluent::Rect ic{ chip.left + SF(4), chip.top + SF(4), chip.left + SF(26), chip.bottom - SF(4) };
                    const vector_icons::VectorIcon vi = it.vectorIcon != vector_icons::VectorIcon::None
                        ? it.vectorIcon : vector_icons::ForDevice(it.kind, it.bluetooth);
                    if (pv.ringStyle && it.percent >= 0) {
                        g_surface.StrokeRoundRect(ic, SF(11), it.charging ? t.blue : (it.low ? t.red : statusCol), SF(2));
                    }
                    g_surface.DrawVectorIcon(vi, ic, SF(14), statusCol);
                    g_surface.DrawText(txt, { ic.right + SF(4), chip.top, chip.right - SF(4), chip.bottom },
                                       fluent::FontRole::CaptionBold11, it.dim ? tbSub : tbFg,
                                       fluent::Align::Left, true, false, false);
                    cx = chip.left - SF(8);
                }
            }
        }
        y += boxH + SF(14);
    }

    if (g_settingsLoaded) {
        y += static_cast<float>(PaintSettingsRowsBlock(g_settings.tabs[static_cast<int>(panel::Tab::Appearance)],
                                                       area, t, left, right, y));
    }
    return static_cast<int>(y + static_cast<float>(g_scrollY[kTabAppearance]) - static_cast<float>(area.top) + SF(20));
}

int PaintSettingsTab(const RECT& area, const fluent::Theme& t) {
    const bool rtl = i18n::Rtl();
    const float pad = SF(kPad);
    const float left = static_cast<float>(area.left) + pad;
    const float maxW = std::min(static_cast<float>(area.right - area.left) - 2.0f * pad, SF(860.0f));
    const float right = left + maxW;
    float y = static_cast<float>(area.top) + pad - static_cast<float>(g_scrollY[kTabSettings]);

    // Header + 3-category progressive disclosure switcher
    const std::wstring subNames[3] = { T(L"Alerts"), T(L"Tracking & Polling"), T(L"General") };
    y = PaintTabHeaderWithSegments(T(L"Settings"), subNames, 3, g_settingsSubTab,
                                   ZoneKind::SettingsSubTab, area, t, left, right, y, rtl);

    if (g_settingsLoaded) {
        const auto& batRows = g_settings.tabs[static_cast<int>(panel::Tab::Batteries)];
        if (g_settingsSubTab == 0 || g_settingsSubTab == 1) {
            const int wantGroup = (g_settingsSubTab == 0) ? 1 : 2;
            std::vector<panel::Row> groupedRows;
            for (const auto& row : batRows) {
                if (row.group == wantGroup) groupedRows.push_back(row);
            }
            y += static_cast<float>(PaintSettingsRowsBlock(groupedRows, area, t, left, right, y));
        } else {
            y += static_cast<float>(PaintSettingsRowsBlock(g_settings.tabs[static_cast<int>(panel::Tab::General)],
                                                           area, t, left, right, y));
        }
    }
    return static_cast<int>(y + static_cast<float>(g_scrollY[kTabSettings]) - static_cast<float>(area.top) + SF(20));
}

void PaintHub(HWND w) {
    PAINTSTRUCT ps{};
    HDC screen = BeginPaint(w, &ps);
    RECT bounds{};
    GetClientRect(w, &bounds);
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    if (width <= 0 || height <= 0) {
        EndPaint(w, &ps);
        return;
    }

    if (!g_surface.Begin(screen, width, height, g_dpi)) {
        EndPaint(w, &ps);
        return;
    }

    g_zones.clear();
    g_chartPlotRc = RECT{};
    g_chartScreenPts.clear();
    const bool light = CurrentLight();
    g_light = light;
    const fluent::Theme t = fluent::BuildTheme(light, g_hasBackdrop, fluent::SystemAccent(light), CurrentPreset());
    g_surface.Clear(t.canvas);

    PaintSidebar(t, height);

    const RECT contentArea{ S(kSidebarW), 0, width, height };
    g_surface.PushClip(fluent::FromRECT(contentArea));
    if (!InSubpage()) {
        if (g_editHwnd) ShowWindow(g_editHwnd, SW_HIDE);
        g_editVisible = false;
    }

    int measuredH = 0;
    if (InSubpage()) {
        measuredH = PaintSubpageView(contentArea, t);
        g_subContentH = measuredH;
    } else {
        switch (g_selectedTab) {
            case kTabOverview:   measuredH = PaintOverview(contentArea, t); break;
            case kTabDevices:    measuredH = PaintDevicesAndHistory(contentArea, t); break;
            case kTabVitals:     measuredH = PaintSystemVitals(contentArea, t); break;
            case kTabAppearance: measuredH = PaintAppearanceTab(contentArea, t); break;
            case kTabSettings:   measuredH = PaintSettingsTab(contentArea, t); break;
        }
        g_contentH[g_selectedTab] = measuredH;
    }

    if (g_kbFocusVisible) {
        const int fi = FindZoneIndex(g_focusId);
        if (fi >= 0 && !g_zones[fi].sidebar) {
            g_surface.DrawFocusRing(fluent::FromRECT(g_zones[fi].rc), SF(7.0f), t);
        }
    }

    const int contentH = InSubpage() ? g_subContentH : g_contentH[g_selectedTab];
    const int scrollY = InSubpage() ? g_subScrollY : g_scrollY[g_selectedTab];
    const int maxScroll = std::max(0, contentH - height);
    g_sbVisible = false;
    g_sbTrackRc = RECT{};
    g_sbThumbRc = RECT{};
    if (maxScroll > 0 && contentH > 0) {
        g_sbVisible = true;
        g_sbContentH = contentH;
        g_sbViewportH = height;
        const float trackTop = SF(8);
        const float trackH = static_cast<float>(std::max(12, height - S(16)));
        const float thumbH = std::max(SF(32), trackH * static_cast<float>(height) / static_cast<float>(contentH));
        const float thumbY = trackTop + (trackH - thumbH) * static_cast<float>(scrollY) / static_cast<float>(maxScroll);
        g_sbTrackRc = { width - S(16), S(4), width, height - S(4) };
        g_sbThumbRc = { width - S(16), static_cast<LONG>(std::floor(thumbY)),
                        width, static_cast<LONG>(std::ceil(thumbY + thumbH)) };
        if (g_sbHover || g_sbDragging) {
            g_surface.FillRoundRect({ static_cast<float>(width - S(10)), trackTop,
                                      static_cast<float>(width - S(1)), trackTop + trackH },
                                    SF(4.5f), fluent::WithAlpha(t.border, 0.35f));
            g_surface.FillRoundRect({ static_cast<float>(width - S(9)), thumbY,
                                      static_cast<float>(width - S(2)), thumbY + thumbH },
                                    SF(3.5f), g_sbDragging ? t.accent : t.textSecondary);
        } else {
            g_surface.FillRoundRect({ static_cast<float>(width - S(7)), thumbY,
                                      static_cast<float>(width - S(2)), thumbY + thumbH },
                                    SF(2.5f), t.scrollbar);
        }
    }

    g_surface.PopClip();
    g_surface.End();
    EndPaint(w, &ps);
}

void ClampActiveScroll(int clientH) {
    if (InSubpage()) {
        const int maxS = std::max(0, g_subContentH - clientH);
        g_subScrollY = std::clamp(g_subScrollY, 0, maxS);
    } else {
        const int maxS = std::max(0, g_contentH[g_selectedTab] - clientH);
        g_scrollY[g_selectedTab] = std::clamp(g_scrollY[g_selectedTab], 0, maxS);
    }
}

void PushSubpage(UINT popupId) {
    if (!popupId || !g_host.buildSubpage) return;
    panel::SubpageModel model;
    if (!g_host.buildSubpage(popupId, model)) return;
    g_subStack.push_back({ popupId, std::move(model), L"" });
    g_subScrollY = 0;
    g_hoverId = {};
    g_pressedId = {};
    g_focusId = {};
    if (g_dashWnd) {
        InvalidateRect(g_dashWnd, nullptr, FALSE);
        UpdateWindow(g_dashWnd);
    }
    SyncEditControl(true);
}

void PopSubpage() {
    if (g_subStack.empty()) return;
    g_subStack.pop_back();
    g_subScrollY = 0;
    g_hoverId = {};
    g_pressedId = {};
    g_focusId = {};
    ReloadSettingsModel();
    SyncEditControl(false);
    if (g_dashWnd) {
        SetFocus(g_dashWnd);
        InvalidateRect(g_dashWnd, nullptr, FALSE);
    }
}

void SubmitInlineInput() {
    if (!InSubpage() || !g_subStack.back().model.input.present || !g_editHwnd) return;
    const int len = GetWindowTextLengthW(g_editHwnd);
    std::vector<wchar_t> buf(static_cast<size_t>(std::max(0, len)) + 1, 0);
    if (len > 0) GetWindowTextW(g_editHwnd, buf.data(), len + 1);
    std::wstring err;
    const UINT pid = g_subStack.back().popupId;
    const UINT tag = g_subStack.back().model.input.submitTag;
    if (g_host.submitInput) {
        if (!g_host.submitInput(pid, tag, buf.data(), err)) {
            g_subStack.back().errorText = err;
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            SetFocus(g_editHwnd);
            return;
        }
    }
    g_subStack.back().errorText.clear();
    PopSubpage();
}

void HandleZoneClick(int zi) {
    if (zi < 0 || zi >= static_cast<int>(g_zones.size())) return;
    const HitZone z = g_zones[zi];

    switch (z.kind) {
        case ZoneKind::NavTab:
            g_subStack.clear();
            SyncEditControl(false);
            g_selectedTab = z.idx;
            StartNavAnimation(z.idx);
            ReloadSettingsModel();
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::SidebarRefresh:
            if (g_host.refreshNow) g_host.refreshNow();
            ReloadSettingsModel();
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::OverviewVital:
            g_subStack.clear();
            g_vitalsSubTab = 0;
            g_scrollY[kTabVitals] = 0;
            g_selectedTab = kTabVitals;
            StartNavAnimation(kTabVitals);
            ReloadSettingsModel();
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::OverviewDevice:
            g_subStack.clear();
            g_selectedDeviceIndex = z.idx;
            g_deviceSubTab = 0;
            g_selectedTab = kTabDevices;
            StartNavAnimation(kTabDevices);
            g_scrollY[kTabDevices] = 0;
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::DevicePill:
            g_selectedDeviceIndex = z.idx;
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::DeviceSubTab:
            g_deviceSubTab = z.idx;
            g_scrollY[kTabDevices] = 0;
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::VitalsSubTab:
            g_vitalsSubTab = z.idx;
            g_scrollY[kTabVitals] = 0;
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::SettingsSubTab:
            g_settingsSubTab = z.idx;
            g_scrollY[kTabSettings] = 0;
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::BreadcrumbStep:
            if (z.idx <= 0) {
                g_subStack.clear();
                g_subScrollY = 0;
                SyncEditControl(false);
                ReloadSettingsModel();
            } else if (z.idx < static_cast<int>(g_subStack.size())) {
                g_subStack.resize(static_cast<size_t>(z.idx));
                g_subScrollY = 0;
                ReloadSettingsModel();
                SyncEditControl(true);
            }
            if (g_dashWnd) InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::HistDays:
            g_histDays = z.idx;
            InvalidateRect(g_dashWnd, nullptr, FALSE);
            break;
        case ZoneKind::ExportCsv:
            if (g_selectedDeviceIndex >= 0 && g_selectedDeviceIndex < static_cast<int>(g_devices.size())) {
                const auto& d = g_devices[g_selectedDeviceIndex];
                battery_history::ExportCsvFor(g_dashWnd, d.key, d.name);
            }
            break;
        case ZoneKind::ClearHistory:
            if (g_selectedDeviceIndex >= 0 && g_selectedDeviceIndex < static_cast<int>(g_devices.size())) {
                const auto& d = g_devices[g_selectedDeviceIndex];
                if (battery_history::ClearDeviceHistory(g_dashWnd, d.key)) {
                    g_store = battery_history::GetStore();
                    InvalidateRect(g_dashWnd, nullptr, FALSE);
                }
            }
            break;
        case ZoneKind::SpeedTest:
            if (!g_vitals.netTesting) {
                if (g_host.speedTest) g_host.speedTest();
                else if (g_speedTestHandler) g_speedTestHandler();
            }
            break;
        case ZoneKind::CleanRam:
            if (!g_vitals.ramCleaning && g_host.cleanRam) g_host.cleanRam();
            break;
        case ZoneKind::SettingsUp:
        case ZoneKind::SettingsDown:
        case ZoneKind::SettingsSwitch:
        case ZoneKind::SettingsSegLeft:
        case ZoneKind::SettingsSegRight:
            if (g_host.runCommand && z.cmd) {
                g_host.runCommand(z.cmd);
                ReloadSettingsModel();
                InvalidateRect(g_dashWnd, nullptr, FALSE);
            }
            break;
        case ZoneKind::SettingsMore:
            PushSubpage(z.cmd);
            break;
        case ZoneKind::SettingsRow:
            if (g_host.buildSubpage) {
                panel::SubpageModel probe;
                if (g_host.buildSubpage(z.cmd, probe)) {
                    PushSubpage(z.cmd);
                    break;
                }
            }
            if (g_host.runCommand && z.cmd) {
                g_host.runCommand(z.cmd);
                ReloadSettingsModel();
                InvalidateRect(g_dashWnd, nullptr, FALSE);
            }
            break;
        case ZoneKind::SubBack:
            PopSubpage();
            break;
        case ZoneKind::SubSubmit:
            SubmitInlineInput();
            break;
        case ZoneKind::SubReset:
            if (g_host.runCommand && z.cmd) {
                g_host.runCommand(z.cmd);
                ReloadSettingsModel();
                InvalidateRect(g_dashWnd, nullptr, FALSE);
                SyncEditControl(true);
            }
            break;
        case ZoneKind::SubItem:
            if (InSubpage() && z.idx >= 0 && z.idx < static_cast<int>(g_subStack.back().model.items.size())) {
                const auto it = g_subStack.back().model.items[z.idx];
                if (it.grayed) break;
                if (it.subPopupId != 0) {
                    PushSubpage(it.subPopupId);
                } else if (it.cmd != 0) {
                    if (g_host.runCommand) g_host.runCommand(it.cmd);
                    if (it.kind == panel::OptionKind::Radio) PopSubpage();
                    else {
                        ReloadSettingsModel();
                        InvalidateRect(g_dashWnd, nullptr, FALSE);
                    }
                }
            }
            break;
        case ZoneKind::None:
        default:
            break;
    }
}

LRESULT CALLBACK DashboardProc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g_dashWnd = w;
            g_dpi = GetDpiForWindow(w);
            if (!g_dpi) g_dpi = 96;
            ApplyCurrentTheme(w, false);
            StartNavAnimation(g_selectedTab);
            ReloadSettingsModel();
            return 0;
        }
        case WM_SETTINGCHANGE:
            if (lp && !lstrcmpW(reinterpret_cast<LPCWSTR>(lp), L"ImmersiveColorSet")) {
                ApplyCurrentTheme(w, true);
            }
            break;
        case WM_DPICHANGED: {
            g_dpi = HIWORD(wp);
            const bool light = CurrentLight();
            ApplyWindowIcons(w, light);
            UpdateEditFontAndBrush(fluent::BuildTheme(light, g_hasBackdrop, fluent::SystemAccent(light), CurrentPreset()));
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(w, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_TIMER:
            if (wp == kAnimTimerId) {
                if (!StepAnimations()) KillTimer(w, kAnimTimerId);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            break;
        case MSG_EDIT_SUBMIT:
            SubmitInlineInput();
            return 0;
        case MSG_EDIT_CANCEL:
            PopSubpage();
            return 0;
        case WM_COMMAND:
            if (LOWORD(wp) == kEditId && (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)) {
                g_editFocused = (HIWORD(wp) == EN_SETFOCUS);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            break;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORSTATIC:
            if (reinterpret_cast<HWND>(lp) == g_editHwnd) {
                const bool light = CurrentLight();
                const fluent::Theme t = fluent::BuildTheme(light, g_hasBackdrop, fluent::SystemAccent(light), CurrentPreset());
                UpdateEditFontAndBrush(t);
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetTextColor(hdc, fluent::ToColorRef(t.text));
                SetBkColor(hdc, fluent::ToColorRef(t.editBg));
                return reinterpret_cast<LRESULT>(g_editBrush);
            }
            break;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(w, &pt);
                bool overZone = g_sbVisible && (g_sbDragging || PtInRect(&g_sbTrackRc, pt) != FALSE);
                if (!overZone) {
                    for (int i = static_cast<int>(g_zones.size()) - 1; i >= 0; --i) {
                        if (PtInRect(&g_zones[i].rc, pt)) {
                            overZone = true;
                            break;
                        }
                    }
                }
                SetCursor(LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(overZone ? IDC_HAND : IDC_ARROW)));
                return TRUE;
            }
            break;
        case WM_MOUSEMOVE: {
            if (!g_trackingLeave) {
                TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, w, 0 };
                TrackMouseEvent(&tme);
                g_trackingLeave = true;
            }
            const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (g_sbDragging) {
                ApplyScrollbarDrag(w, pt.y);
                return 0;
            }
            ZoneId found{};
            for (int i = static_cast<int>(g_zones.size()) - 1; i >= 0; --i) {
                if (PtInRect(&g_zones[i].rc, pt)) {
                    found = g_zones[i].Id();
                    break;
                }
            }
            const bool overSb = g_sbVisible && PtInRect(&g_sbTrackRc, pt) != FALSE;
            const bool inChart = PtInRect(&g_chartPlotRc, pt) != FALSE && !g_chartScreenPts.empty();
            const bool chartMoved = inChart && (g_chartMousePt.x != pt.x || g_chartMousePt.y != pt.y);
            const bool hoverChanged = (found != g_hoverId) || (overSb != g_sbHover) || (inChart != g_chartHovering) || chartMoved;
            g_hoverId = found;
            g_sbHover = overSb;
            g_chartHovering = inChart;
            g_chartMousePt = pt;
            if (hoverChanged) {
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            g_trackingLeave = false;
            if (g_hoverId.valid() || g_chartHovering || (g_sbHover && !g_sbDragging)) {
                g_hoverId = {};
                g_chartHovering = false;
                if (!g_sbDragging) g_sbHover = false;
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONDOWN: {
            const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            g_kbFocusVisible = false;
            if (g_sbVisible && PtInRect(&g_sbTrackRc, pt)) {
                g_pressedId = {};
                g_sbDragging = true;
                g_sbHover = true;
                if (PtInRect(&g_sbThumbRc, pt)) {
                    g_sbDragOffsetY = pt.y - g_sbThumbRc.top;
                } else {
                    g_sbDragOffsetY = (g_sbThumbRc.bottom - g_sbThumbRc.top) / 2;
                    ApplyScrollbarDrag(w, pt.y);
                }
                SetCapture(w);
                SetFocus(w);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            ZoneId hit{};
            for (int i = static_cast<int>(g_zones.size()) - 1; i >= 0; --i) {
                if (PtInRect(&g_zones[i].rc, pt)) {
                    hit = g_zones[i].Id();
                    break;
                }
            }
            g_pressedId = hit;
            g_hoverId = hit;
            if (hit.valid()) {
                g_focusId = hit;
                SetCapture(w);
            }
            SetFocus(w);
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONUP: {
            const POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            if (g_sbDragging) {
                g_sbDragging = false;
                g_sbHover = g_sbVisible && PtInRect(&g_sbTrackRc, pt) != FALSE;
                if (GetCapture() == w) ReleaseCapture();
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            const ZoneId pressed = g_pressedId;
            g_pressedId = {};
            if (GetCapture() == w) ReleaseCapture();
            int hitIdx = -1;
            for (int i = static_cast<int>(g_zones.size()) - 1; i >= 0; --i) {
                if (PtInRect(&g_zones[i].rc, pt)) {
                    hitIdx = i;
                    break;
                }
            }
            if (hitIdx >= 0 && (!pressed.valid() || g_zones[hitIdx].Id() == pressed)) {
                HandleZoneClick(hitIdx);
            } else if (pressed.valid()) {
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (g_sbDragging || g_pressedId.valid()) {
                g_sbDragging = false;
                g_pressedId = {};
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wp);
            RECT rc{};
            GetClientRect(w, &rc);
            const int step = MulDiv(delta, S(56), WHEEL_DELTA);
            if (InSubpage()) {
                g_subScrollY -= step;
                ClampActiveScroll(rc.bottom - rc.top);
            } else {
                g_scrollY[g_selectedTab] -= step;
                ClampActiveScroll(rc.bottom - rc.top);
            }
            InvalidateRect(w, nullptr, FALSE);
            return 0;
        }
        case WM_KEYDOWN: {
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            if (ctrl && wp >= '1' && wp <= '5') {
                const int targetTab = static_cast<int>(wp - '1');
                g_subStack.clear();
                SyncEditControl(false);
                g_selectedTab = targetTab;
                StartNavAnimation(targetTab);
                ReloadSettingsModel();
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (wp == VK_F5 || (ctrl && wp == 'R')) {
                if (g_host.refreshNow) g_host.refreshNow();
                ReloadSettingsModel();
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if (wp == VK_BACK && InSubpage() && !g_editFocused) {
                PopSubpage();
                return 0;
            }
            if (wp == VK_ESCAPE) {
                if (InSubpage()) PopSubpage();
                else DestroyWindow(w);
                return 0;
            }
            if (wp == VK_TAB && !g_zones.empty()) {
                const bool backwards = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                const int n = static_cast<int>(g_zones.size());
                const int cur = FindZoneIndex(g_focusId);
                const int next = (cur < 0) ? (backwards ? (n - 1) : 0) : ((cur + (backwards ? -1 : 1) + n) % n);
                g_focusId = g_zones[next].Id();
                g_kbFocusVisible = true;
                if (!g_zones[next].sidebar) {
                    RECT rc{};
                    GetClientRect(w, &rc);
                    const int clientH = rc.bottom - rc.top;
                    const RECT& zr = g_zones[next].rc;
                    const int padPx = S(24);
                    int delta = 0;
                    if (zr.top < padPx) delta = zr.top - padPx;
                    else if (zr.bottom > clientH - padPx) delta = zr.bottom - (clientH - padPx);
                    if (delta != 0) {
                        if (InSubpage()) g_subScrollY += delta;
                        else g_scrollY[g_selectedTab] += delta;
                        ClampActiveScroll(clientH);
                    }
                }
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            if ((wp == VK_RETURN || wp == VK_SPACE) && g_kbFocusVisible) {
                const int fi = FindZoneIndex(g_focusId);
                if (fi >= 0) {
                    HandleZoneClick(fi);
                    return 0;
                }
            }
            if (wp == VK_DOWN || wp == VK_UP || wp == VK_NEXT || wp == VK_PRIOR) {
                RECT rc{};
                GetClientRect(w, &rc);
                const int clientH = rc.bottom - rc.top;
                const int step = (wp == VK_NEXT || wp == VK_PRIOR) ? std::max(S(60), clientH - S(80)) : S(48);
                const int dir = (wp == VK_DOWN || wp == VK_NEXT) ? 1 : -1;
                if (InSubpage()) g_subScrollY += dir * step;
                else g_scrollY[g_selectedTab] += dir * step;
                ClampActiveScroll(clientH);
                InvalidateRect(w, nullptr, FALSE);
                return 0;
            }
            break;
        }
        case WM_SYSKEYDOWN:
            if (wp == VK_LEFT && (lp & (1 << 29)) != 0 && InSubpage()) {
                PopSubpage();
                return 0;
            }
            break;
        case WM_GETMINMAXINFO: {
            auto* info = reinterpret_cast<MINMAXINFO*>(lp);
            if (info) {
                info->ptMinTrackSize.x = S(920);
                info->ptMinTrackSize.y = S(620);
            }
            return 0;
        }
        case WM_EXITSIZEMOVE:
            CaptureNormalRect(w);
            return 0;
        case WM_SIZE:
            if (w && wp != SIZE_MINIMIZED) {
                if (wp == SIZE_RESTORED) CaptureNormalRect(w);
                RECT rc{};
                GetClientRect(w, &rc);
                ClampActiveScroll(rc.bottom - rc.top);
                InvalidateRect(w, nullptr, FALSE);
            }
            return 0;
        case WM_PAINT:
            PaintHub(w);
            return 0;
        case WM_ERASEBKGND:
            return 1;
        case WM_CLOSE:
            SaveWindowPlacementToReg(w);
            DestroyWindow(w);
            return 0;
        case WM_DESTROY:
            SaveWindowPlacementToReg(w);
            KillTimer(w, kAnimTimerId);
            g_dashWnd = nullptr;
            g_editHwnd = nullptr;
            g_origEditProc = nullptr;
            if (g_editFont) { DeleteObject(g_editFont); g_editFont = nullptr; }
            if (g_editBrush) { DeleteObject(g_editBrush); g_editBrush = nullptr; }
            g_editBrushCol = CLR_INVALID;
            g_editFocused = false;
            g_subStack.clear();
            g_zones.clear();
            g_hoverId = {};
            g_pressedId = {};
            g_focusId = {};
            g_kbFocusVisible = false;
            g_trackingLeave = false;
            g_sbVisible = false;
            g_sbHover = false;
            g_sbDragging = false;
            g_sbTrackRc = RECT{};
            g_sbThumbRc = RECT{};
            g_switchAnims.clear();
            g_navAnimInit = false;
            g_navAnimActive = false;
            g_chartPlotRc = RECT{};
            g_chartScreenPts.clear();
            g_chartHovering = false;
            memory_trim::Soon();
            return 0;
    }
    return DefWindowProcW(w, msg, wp, lp);
}

}  // namespace

void SetHost(const HubHost& host) {
    g_host = host;
    if (g_dashWnd && IsWindow(g_dashWnd)) {
        ReloadSettingsModel();
        InvalidateRect(g_dashWnd, nullptr, FALSE);
    }
}

void RefreshSettings() {
    if (!g_dashWnd || !IsWindow(g_dashWnd)) return;
    ReloadSettingsModel();
    InvalidateRect(g_dashWnd, nullptr, FALSE);
}

void RefreshTheme() {
    if (!g_dashWnd || !IsWindow(g_dashWnd)) return;
    ApplyCurrentTheme(g_dashWnd, true);
}

void Show(HWND owner, int initialTab) {
    if (initialTab >= kTabOverview && initialTab <= kTabSettings) {
        if (g_selectedTab != initialTab) {
            g_subStack.clear();
            SyncEditControl(false);
            g_selectedTab = initialTab;
        }
    }
    StartNavAnimation(g_selectedTab);
    ReloadSettingsModel();

    if (g_dashWnd && IsWindow(g_dashWnd)) {
        if (IsIconic(g_dashWnd)) ShowWindow(g_dashWnd, SW_RESTORE);
        else ShowWindow(g_dashWnd, SW_SHOW);
        SetForegroundWindow(g_dashWnd);
        InvalidateRect(g_dashWnd, nullptr, FALSE);
        return;
    }

    HINSTANCE inst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = inst;
    wc.lpfnWndProc = DashboardProc;
    wc.hIcon = reinterpret_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                  GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED));
    wc.hIconSm = reinterpret_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    wc.hCursor = LoadCursorW(nullptr, reinterpret_cast<LPCWSTR>(IDC_ARROW));
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kDashboardClass;
    RegisterClassExW(&wc);

    RECT bounds{ 0, 0, 1080, 720 };
    AdjustWindowRectEx(&bounds, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_APPWINDOW);

    g_dashWnd = CreateWindowExW(WS_EX_APPWINDOW, kDashboardClass, L"Taskbar Vitals",
                                WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                                bounds.right - bounds.left, bounds.bottom - bounds.top,
                                owner, nullptr, inst, nullptr);
    if (!g_dashWnd) return;

    const UINT dpi = GetDpiForWindow(g_dashWnd);
    const UINT useDpi = dpi ? dpi : 96;
    RECT savedRect{};
    bool wantMax = false;
    if (LoadWindowPlacementFromReg(savedRect, wantMax)) {
        HMONITOR mon = MonitorFromRect(&savedRect, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(mon, &mi);
        const int minW = MulDiv(920, static_cast<int>(useDpi), 96);
        const int minH = MulDiv(620, static_cast<int>(useDpi), 96);
        const int w = std::max(minW, static_cast<int>(savedRect.right - savedRect.left));
        const int h = std::max(minH, static_cast<int>(savedRect.bottom - savedRect.top));
        const RECT clamped = fluent::ClampRectToWorkArea(savedRect.left, savedRect.top, w, h, mi.rcWork, 8);
        SetWindowPos(g_dashWnd, nullptr, clamped.left, clamped.top,
                     clamped.right - clamped.left, clamped.bottom - clamped.top, SWP_NOZORDER);
        g_lastNormalRect = clamped;
        g_hasLastNormalRect = true;
        ShowWindow(g_dashWnd, wantMax ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    } else {
        const int targetW = MulDiv(1080, static_cast<int>(useDpi), 96);
        const int targetH = MulDiv(720, static_cast<int>(useDpi), 96);
        RECT sized{ 0, 0, targetW, targetH };
        AdjustWindowRectExForDpi(&sized, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_APPWINDOW, useDpi);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromWindow(g_dashWnd, MONITOR_DEFAULTTONEAREST), &mi);
        const RECT clamped = fluent::ClampRectToWorkArea(
            (mi.rcWork.left + mi.rcWork.right - (sized.right - sized.left)) / 2,
            (mi.rcWork.top + mi.rcWork.bottom - (sized.bottom - sized.top)) / 2,
            sized.right - sized.left, sized.bottom - sized.top, mi.rcWork, 12);
        SetWindowPos(g_dashWnd, nullptr, clamped.left, clamped.top,
                     clamped.right - clamped.left, clamped.bottom - clamped.top, SWP_NOZORDER);
        CaptureNormalRect(g_dashWnd);
        ShowWindow(g_dashWnd, SW_SHOWNORMAL);
    }
    UpdateWindow(g_dashWnd);
    SetForegroundWindow(g_dashWnd);
}

void Close() {
    if (g_dashWnd && IsWindow(g_dashWnd)) {
        DestroyWindow(g_dashWnd);
    }
}

bool IsOpen() {
    return g_dashWnd && IsWindow(g_dashWnd);
}

void UpdateDevices(const std::vector<DeviceStatus>& devices, const battery_history::Store& store) {
    g_devices = devices;
    g_store = store;
    if (g_selectedDeviceIndex >= static_cast<int>(g_devices.size())) {
        g_selectedDeviceIndex = 0;
    }
    if (g_dashWnd && IsWindow(g_dashWnd)) {
        InvalidateRect(g_dashWnd, nullptr, FALSE);
    }
}

void UpdateVitals(const VitalsSnapshot& vitals) {
    g_vitals = vitals;
    if (g_dashWnd && IsWindow(g_dashWnd)) {
        InvalidateRect(g_dashWnd, nullptr, FALSE);
    }
}

void SetSpeedTestHandler(void (*fn)()) {
    g_speedTestHandler = fn;
}

void SelectDevice(const std::wstring& key) {
    for (size_t i = 0; i < g_devices.size(); ++i) {
        if (g_devices[i].key == key) {
            g_selectedDeviceIndex = static_cast<int>(i);
            g_selectedTab = kTabDevices;
            g_deviceSubTab = 0;
            g_subStack.clear();
            SyncEditControl(false);
            StartNavAnimation(kTabDevices);
            if (g_dashWnd && IsWindow(g_dashWnd)) {
                InvalidateRect(g_dashWnd, nullptr, FALSE);
            }
            break;
        }
    }
}

}  // namespace dashboard
