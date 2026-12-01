#include "fluent_ui.h"

#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>

#include <cstring>
#include <unordered_map>

namespace fluent {
namespace {

template <class T>
void ReleaseCom(T*& p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

ID2D1Factory* g_d2dFactory = nullptr;
IDWriteFactory* g_dwriteFactory = nullptr;

std::wstring g_fontText;
std::wstring g_fontDisplay;
std::wstring g_fontIcons;
bool g_fontsResolved = false;

std::wstring ResolveFamily(IDWriteFactory* dw, const wchar_t* preferred, const wchar_t* fallback) {
    if (!dw) return fallback;
    IDWriteFontCollection* coll = nullptr;
    if (FAILED(dw->GetSystemFontCollection(&coll, FALSE)) || !coll) return fallback;
    UINT32 idx = 0;
    BOOL exists = FALSE;
    HRESULT hr = coll->FindFamilyName(preferred, &idx, &exists);
    coll->Release();
    if (SUCCEEDED(hr) && exists) return preferred;
    return fallback;
}

bool EnsureFactories() {
    if (!g_d2dFactory) {
        D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2dFactory);
    }
    if (!g_dwriteFactory) {
        DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&g_dwriteFactory));
    }
    if (!g_fontsResolved && g_dwriteFactory) {
        g_fontsResolved = true;
        g_fontText = ResolveFamily(g_dwriteFactory, L"Segoe UI Variable Text", L"Segoe UI");
        g_fontDisplay = ResolveFamily(g_dwriteFactory, L"Segoe UI Variable Display", L"Segoe UI");
        g_fontIcons = ResolveFamily(g_dwriteFactory, L"Segoe Fluent Icons", L"Segoe MDL2 Assets");
    }
    return g_d2dFactory != nullptr && g_dwriteFactory != nullptr;
}

D2D1_COLOR_F ToD2D(Color c) {
    return D2D1::ColorF(c.r, c.g, c.b, c.a);
}

D2D1_RECT_F ToD2DRect(const Rect& r) {
    return D2D1::RectF(r.left, r.top, r.right, r.bottom);
}

std::uint64_t IconCacheKey(vector_icons::VectorIcon icon, int sizePx, Color color) {
    return (static_cast<std::uint64_t>(static_cast<int>(icon)) << 48) |
           (static_cast<std::uint64_t>(sizePx & 0xFFFF) << 32) |
           static_cast<std::uint64_t>(PackColor(color));
}

}  // namespace

bool ApplyBackdrop(HWND hwnd, Backdrop kind, bool light, ThemePreset preset) {
    if (!hwnd) return false;
    static HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dwm) return false;

    using SetAttrFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    using ExtendFn = HRESULT(WINAPI*)(HWND, const MARGINS*);
    auto setAttr = reinterpret_cast<SetAttrFn>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute")));
    auto extendFrame = reinterpret_cast<ExtendFn>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmExtendFrameIntoClientArea")));
    if (!setAttr) return false;

    const BOOL dark = light ? FALSE : TRUE;
    constexpr DWORD kDarkMode = 20;
    constexpr DWORD kDarkModeOld = 19;
    if (FAILED(setAttr(hwnd, kDarkMode, &dark, sizeof(dark)))) {
        setAttr(hwnd, kDarkModeOld, &dark, sizeof(dark));
    }

    constexpr DWORD kWindowCornerPreference = 33;
    constexpr DWORD kCornerRound = 2;
    setAttr(hwnd, kWindowCornerPreference, &kCornerRound, sizeof(kCornerRound));

    if (kind == Backdrop::Acrylic) {
        constexpr DWORD kBorderColor = 34;
        const COLORREF border = light ? RGB(206, 206, 206)
                                      : (preset == ThemePreset::GlassDark ? RGB(68, 76, 92) : RGB(66, 66, 66));
        setAttr(hwnd, kBorderColor, &border, sizeof(border));
    }
    {
        constexpr DWORD kCaptionColor = 35;
        constexpr DWORD kDwmColorDefault = 0xFFFFFFFFu;
        const COLORREF caption = (!light && preset == ThemePreset::GlassDark)
            ? RGB(14, 17, 25)
            : static_cast<COLORREF>(kDwmColorDefault);
        setAttr(hwnd, kCaptionColor, &caption, sizeof(caption));
    }

    if (kind == Backdrop::None || !extendFrame) return false;

    constexpr DWORD kSystemBackdropType = 38;
    int backdropVal = 2;  // DWMSBT_MAINWINDOW (Mica)
    if (kind == Backdrop::Acrylic) backdropVal = 3;
    else if (kind == Backdrop::MicaAlt) backdropVal = 4;

    HRESULT hr = setAttr(hwnd, kSystemBackdropType, &backdropVal, sizeof(backdropVal));
    if (FAILED(hr) && kind == Backdrop::Acrylic) {
        backdropVal = 4;  // Fallback from Acrylic to Tabbed MicaAlt, then Mica
        hr = setAttr(hwnd, kSystemBackdropType, &backdropVal, sizeof(backdropVal));
    }
    if (FAILED(hr) && (kind == Backdrop::MicaAlt || kind == Backdrop::Acrylic)) {
        backdropVal = 2;
        hr = setAttr(hwnd, kSystemBackdropType, &backdropVal, sizeof(backdropVal));
    }
    if (FAILED(hr)) return false;

    const MARGINS margins{ -1, -1, -1, -1 };
    if (FAILED(extendFrame(hwnd, &margins))) return false;
    return true;
}

void Shutdown() {
    ReleaseCom(g_dwriteFactory);
    ReleaseCom(g_d2dFactory);
}

HFONT CreateEditFont(UINT dpi, int logicalPx) {
    const int px = ScaleDip(logicalPx, dpi);
    for (const wchar_t* face : { L"Segoe UI Variable Text", L"Segoe UI" }) {
        HFONT h = CreateFontW(-px, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                              CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
        if (!h) continue;
        HDC dc = CreateCompatibleDC(nullptr);
        HGDIOBJ old = dc ? SelectObject(dc, h) : nullptr;
        wchar_t got[LF_FACESIZE] = {};
        if (dc) GetTextFaceW(dc, LF_FACESIZE, got);
        if (dc) {
            SelectObject(dc, old);
            DeleteDC(dc);
        }
        if (!_wcsicmp(got, face) || !wcscmp(face, L"Segoe UI")) return h;
        DeleteObject(h);
    }
    return nullptr;
}

struct Surface::Impl {
    ID2D1DCRenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    ID2D1StrokeStyle* roundStroke = nullptr;

    HDC memDC = nullptr;
    HBITMAP dib = nullptr;
    HGDIOBJ oldBmp = nullptr;
    int dibW = 0;
    int dibH = 0;

    HDC paintDC = nullptr;
    int curW = 0;
    int curH = 0;
    UINT curDpi = 96;
    UINT cachedDpi = 0;

    IDWriteTextFormat* formats[9]{};
    IDWriteInlineObject* ellipsis[9]{};
    std::unordered_map<std::uint64_t, ID2D1Bitmap*> iconCache;

    void ClearFormats() {
        for (auto*& e : ellipsis) ReleaseCom(e);
        for (auto*& f : formats) ReleaseCom(f);
        cachedDpi = 0;
    }

    void ClearIcons() {
        for (auto& kv : iconCache) ReleaseCom(kv.second);
        iconCache.clear();
    }

    void ClearTarget() {
        ClearIcons();
        ReleaseCom(brush);
        ReleaseCom(roundStroke);
        ReleaseCom(rt);
    }

    void ClearDib() {
        if (memDC && oldBmp) {
            SelectObject(memDC, oldBmp);
            oldBmp = nullptr;
        }
        if (dib) {
            DeleteObject(dib);
            dib = nullptr;
        }
        if (memDC) {
            DeleteDC(memDC);
            memDC = nullptr;
        }
        dibW = dibH = 0;
    }

    bool EnsureDib(int w, int h) {
        if (memDC && dib && dibW == w && dibH == h) return true;
        ClearDib();
        memDC = CreateCompatibleDC(nullptr);
        if (!memDC) return false;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;  // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        dib = CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dib) {
            DeleteDC(memDC);
            memDC = nullptr;
            return false;
        }
        oldBmp = SelectObject(memDC, dib);
        dibW = w;
        dibH = h;
        return true;
    }

    bool EnsureTarget() {
        if (!EnsureFactories()) return false;
        if (!rt) {
            const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
                D2D1_RENDER_TARGET_TYPE_DEFAULT,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96.0f, 96.0f, D2D1_RENDER_TARGET_USAGE_NONE, D2D1_FEATURE_LEVEL_DEFAULT);
            if (FAILED(g_d2dFactory->CreateDCRenderTarget(&props, &rt)) || !rt) return false;
        }
        if (!brush) {
            if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush)) || !brush) return false;
        }
        if (!roundStroke) {
            const D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
                D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                D2D1_LINE_JOIN_ROUND, 4.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
            g_d2dFactory->CreateStrokeStyle(&sp, nullptr, 0, &roundStroke);
        }
        return true;
    }

    void EnsureFormats(UINT dpi) {
        if (!g_dwriteFactory) return;
        const UINT useDpi = dpi ? dpi : 96;
        if (cachedDpi == useDpi && formats[0]) return;
        ClearFormats();
        struct Spec { const wchar_t* face; float px; DWRITE_FONT_WEIGHT weight; };
        const Spec specs[9] = {
            { g_fontDisplay.c_str(), 28.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD },
            { g_fontDisplay.c_str(), 20.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD },
            { g_fontText.c_str(),    15.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD },
            { g_fontText.c_str(),    14.0f, DWRITE_FONT_WEIGHT_NORMAL    },
            { g_fontText.c_str(),    14.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD },
            { g_fontText.c_str(),    12.0f, DWRITE_FONT_WEIGHT_NORMAL    },
            { g_fontText.c_str(),    12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD },
            { g_fontIcons.c_str(),   16.0f, DWRITE_FONT_WEIGHT_NORMAL    },
            { g_fontIcons.c_str(),   13.0f, DWRITE_FONT_WEIGHT_NORMAL    },
        };
        for (int i = 0; i < 9; ++i) {
            g_dwriteFactory->CreateTextFormat(specs[i].face, nullptr, specs[i].weight,
                                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                              ScaleDipF(specs[i].px, useDpi), L"", &formats[i]);
            if (formats[i]) {
                formats[i]->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                formats[i]->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
                g_dwriteFactory->CreateEllipsisTrimmingSign(formats[i], &ellipsis[i]);
            }
        }
        cachedDpi = useDpi;
    }

    ID2D1SolidColorBrush* Brush(Color c) {
        if (!brush) return nullptr;
        brush->SetColor(ToD2D(c));
        return brush;
    }
};

Surface::Surface() : impl_(new Impl{}) {}

Surface::~Surface() {
    if (!impl_) return;
    impl_->ClearFormats();
    impl_->ClearTarget();
    impl_->ClearDib();
    delete impl_;
    impl_ = nullptr;
}

bool Surface::Begin(HDC paintDC, int width, int height, UINT dpi) {
    if (!impl_ || !paintDC || width <= 0 || height <= 0) return false;
    if (!impl_->EnsureTarget() || !impl_->EnsureDib(width, height)) return false;
    impl_->EnsureFormats(dpi);

    impl_->paintDC = paintDC;
    impl_->curW = width;
    impl_->curH = height;
    impl_->curDpi = dpi ? dpi : 96;

    const RECT rc{ 0, 0, width, height };
    if (FAILED(impl_->rt->BindDC(impl_->memDC, &rc))) return false;
    impl_->rt->BeginDraw();
    // Grayscale AA prevents ClearType color halos when composited over translucent Mica/Acrylic.
    impl_->rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    impl_->rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    return true;
}

bool Surface::End() {
    if (!impl_ || !impl_->rt) return false;
    const HRESULT hr = impl_->rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        impl_->ClearTarget();
        return false;
    }
    if (FAILED(hr)) return false;
    if (impl_->paintDC && impl_->memDC && impl_->curW > 0 && impl_->curH > 0) {
        BitBlt(impl_->paintDC, 0, 0, impl_->curW, impl_->curH, impl_->memDC, 0, 0, SRCCOPY);
    }
    return true;
}

void Surface::Clear(Color color) {
    if (!impl_ || !impl_->rt) return;
    impl_->rt->Clear(ToD2D(color));
}

void Surface::PushClip(const Rect& rect) {
    if (!impl_ || !impl_->rt) return;
    impl_->rt->PushAxisAlignedClip(ToD2DRect(rect), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
}

void Surface::PopClip() {
    if (!impl_ || !impl_->rt) return;
    impl_->rt->PopAxisAlignedClip();
}

void Surface::FillRect(const Rect& rect, Color fill) {
    if (!impl_ || !impl_->rt) return;
    if (auto* b = impl_->Brush(fill)) impl_->rt->FillRectangle(ToD2DRect(rect), b);
}

void Surface::FillRoundRect(const Rect& rect, float radius, Color fill) {
    if (!impl_ || !impl_->rt) return;
    if (auto* b = impl_->Brush(fill)) {
        impl_->rt->FillRoundedRectangle(D2D1::RoundedRect(ToD2DRect(rect), radius, radius), b);
    }
}

void Surface::StrokeRoundRect(const Rect& rect, float radius, Color stroke, float width) {
    if (!impl_ || !impl_->rt || width <= 0.0f) return;
    if (auto* b = impl_->Brush(stroke)) {
        const float inset = width * 0.5f;
        const Rect adj{ rect.left + inset, rect.top + inset, rect.right - inset, rect.bottom - inset };
        if (adj.right > adj.left && adj.bottom > adj.top) {
            impl_->rt->DrawRoundedRectangle(D2D1::RoundedRect(ToD2DRect(adj), std::max(0.0f, radius - inset),
                                                              std::max(0.0f, radius - inset)),
                                            b, width);
        }
    }
}

void Surface::DrawCard(const Rect& rect, float radius, const Theme& theme, bool hovered, bool active,
                       bool strongBorder, bool pressed) {
    Rect drawRc = rect;
    if (pressed) {
        drawRc = { rect.left + 0.75f, rect.top + 0.75f, rect.right - 0.75f, rect.bottom - 0.75f };
    }
    const Color fill = pressed ? theme.controlPressed
                     : active ? theme.cardActive
                     : hovered ? theme.cardHover
                     : theme.card;
    const Color border = (hovered || strongBorder || pressed) ? theme.borderStrong : theme.border;
    FillRoundRect(drawRc, radius, fill);
    if (!pressed && theme.specular.a > 0.0f && drawRc.Width() > radius * 2.0f + 4.0f) {
        FillRect({ drawRc.left + radius, drawRc.top + 1.0f, drawRc.right - radius, drawRc.top + 2.0f }, theme.specular);
    }
    StrokeRoundRect(drawRc, radius, border, 1.0f);
}

void Surface::DrawFocusRing(const Rect& rect, float radius, const Theme& theme) {
    const Rect outer{ rect.left - 1.5f, rect.top - 1.5f, rect.right + 1.5f, rect.bottom + 1.5f };
    StrokeRoundRect(outer, radius + 1.5f, theme.accent, 2.0f);
}

void Surface::DrawText(const std::wstring& text, const Rect& rect, FontRole role, Color color,
                       Align align, bool ellipsis, bool wrap, bool rtl) {
    if (!impl_ || !impl_->rt || !g_dwriteFactory || text.empty()) return;
    const int idx = static_cast<int>(role);
    if (idx < 0 || idx >= 9 || !impl_->formats[idx]) return;
    const float w = std::max(1.0f, rect.Width());
    const float h = std::max(1.0f, rect.Height());

    IDWriteTextLayout* layout = nullptr;
    if (FAILED(g_dwriteFactory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                 impl_->formats[idx], w, h, &layout)) || !layout) {
        return;
    }

    DWRITE_TEXT_ALIGNMENT ta = DWRITE_TEXT_ALIGNMENT_LEADING;
    if (align == Align::Center) ta = DWRITE_TEXT_ALIGNMENT_CENTER;
    else if (align == Align::Right) ta = rtl ? DWRITE_TEXT_ALIGNMENT_LEADING : DWRITE_TEXT_ALIGNMENT_TRAILING;
    else if (rtl) ta = DWRITE_TEXT_ALIGNMENT_TRAILING;

    layout->SetTextAlignment(ta);
    layout->SetReadingDirection(rtl ? DWRITE_READING_DIRECTION_RIGHT_TO_LEFT : DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);

    if (wrap) {
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    } else {
        layout->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        if (ellipsis && impl_->ellipsis[idx]) {
            const DWRITE_TRIMMING trim{ DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };
            layout->SetTrimming(&trim, impl_->ellipsis[idx]);
        }
    }

    if (auto* b = impl_->Brush(color)) {
        impl_->rt->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout, b, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    layout->Release();
}

float Surface::MeasureTextWidth(const std::wstring& text, FontRole role, UINT dpi) {
    if (!impl_ || text.empty() || !EnsureFactories()) return 0.0f;
    impl_->EnsureFormats(dpi ? dpi : impl_->curDpi);
    const int idx = static_cast<int>(role);
    if (idx < 0 || idx >= 9 || !impl_->formats[idx]) return 0.0f;
    IDWriteTextLayout* layout = nullptr;
    if (FAILED(g_dwriteFactory->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                 impl_->formats[idx], 10000.0f, 1000.0f, &layout)) || !layout) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS m{};
    layout->GetMetrics(&m);
    layout->Release();
    return std::ceil(m.widthIncludingTrailingWhitespace);
}

void Surface::DrawVectorIcon(vector_icons::VectorIcon icon, const Rect& box, float iconSize, Color color) {
    if (!impl_ || !impl_->rt || icon == vector_icons::VectorIcon::None) return;
    const int szPx = std::clamp(static_cast<int>(std::floor(iconSize + 0.5f)), 8, 64);
    const std::uint64_t key = IconCacheKey(icon, szPx, color);

    ID2D1Bitmap* bmp = nullptr;
    auto it = impl_->iconCache.find(key);
    if (it != impl_->iconCache.end()) {
        bmp = it->second;
    } else {
        const auto mask = vector_icons::Render(icon, szPx);
        if (mask.w <= 0 || mask.h <= 0 || mask.a.empty()) return;

        std::vector<std::uint32_t> px(static_cast<size_t>(mask.w) * mask.h);
        for (size_t i = 0; i < px.size(); ++i) {
            const float cov = static_cast<float>(mask.a[i]) / 255.0f;
            const float a = std::clamp(cov * color.a, 0.0f, 1.0f);
            const std::uint8_t oa = static_cast<std::uint8_t>(a * 255.0f + 0.5f);
            const std::uint8_t r = static_cast<std::uint8_t>(color.r * a * 255.0f + 0.5f);
            const std::uint8_t g = static_cast<std::uint8_t>(color.g * a * 255.0f + 0.5f);
            const std::uint8_t b = static_cast<std::uint8_t>(color.b * a * 255.0f + 0.5f);
            px[i] = (static_cast<std::uint32_t>(oa) << 24) |
                    (static_cast<std::uint32_t>(r) << 16) |
                    (static_cast<std::uint32_t>(g) << 8) |
                    static_cast<std::uint32_t>(b);
        }

        const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (SUCCEEDED(impl_->rt->CreateBitmap(D2D1::SizeU(mask.w, mask.h), px.data(), mask.w * 4, &props, &bmp)) && bmp) {
            if (impl_->iconCache.size() >= 160) impl_->ClearIcons();
            impl_->iconCache.emplace(key, bmp);
        }
    }
    if (!bmp) return;

    const D2D1_SIZE_F bs = bmp->GetSize();
    const float dx = std::floor(box.left + (box.Width() - bs.width) * 0.5f);
    const float dy = std::floor(box.top + (box.Height() - bs.height) * 0.5f);
    impl_->rt->DrawBitmap(bmp, D2D1::RectF(dx, dy, dx + bs.width, dy + bs.height), 1.0f,
                          D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}

void Surface::DrawSwitch(const Rect& track, bool on, bool grayed, const Theme& theme) {
    DrawSwitch(track, on ? 1.0f : 0.0f, false, false, grayed, theme);
}

void Surface::DrawSwitch(const Rect& track, float progress, bool hovered, bool pressed, bool grayed, const Theme& theme) {
    if (!impl_ || !impl_->rt) return;
    const float p = std::clamp(progress, 0.0f, 1.0f);
    const float r = track.Height() * 0.5f;
    const Color idleTrack = hovered ? theme.controlHover : theme.control;
    const Color fill = grayed ? (p > 0.5f ? theme.borderStrong : theme.card)
                              : LerpColor(idleTrack, theme.accent, p);
    const Color border = grayed ? theme.border : LerpColor(theme.textSecondary, theme.accent, p);
    FillRoundRect(track, r, fill);
    if (grayed || p < 0.99f) StrokeRoundRect(track, r, border, 1.0f);

    const float pad = std::max(3.0f, track.Height() * 0.20f);
    const float baseKnobR = track.Height() * 0.5f - pad;
    const float knobR = baseKnobR + ((hovered && !grayed) ? 0.6f : 0.0f);
    const float cy = (track.top + track.bottom) * 0.5f;
    const float minCx = track.left + pad + baseKnobR;
    const float maxCx = track.right - pad - baseKnobR;
    const float cx = minCx + (maxCx - minCx) * p;
    const Color offKnob = hovered ? theme.text : theme.textSecondary;
    const Color knobCol = grayed ? theme.textDisabled : LerpColor(offKnob, theme.onAccent, p);
    if (pressed && !grayed) {
        const float stretch = 3.2f;
        const float halfW = knobR + stretch * 0.5f;
        const float shifted = std::clamp(cx, track.left + pad + halfW, track.right - pad - halfW);
        FillRoundRect({ shifted - halfW, cy - knobR, shifted + halfW, cy + knobR }, knobR, knobCol);
    } else if (auto* b = impl_->Brush(knobCol)) {
        impl_->rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), knobR, knobR), b);
    }
}

void Surface::DrawProgressBar(const Rect& rect, float fraction, Color fill, Color track) {
    if (!impl_ || !impl_->rt || rect.Width() <= 0.0f || rect.Height() <= 0.0f) return;
    const float r = rect.Height() * 0.5f;
    FillRoundRect(rect, r, track);
    const float clamped = std::clamp(fraction, 0.0f, 1.0f);
    if (clamped > 0.0f) {
        const float fillW = std::max(rect.Height(), rect.Width() * clamped);
        FillRoundRect({ rect.left, rect.top, std::min(rect.right, rect.left + fillW), rect.bottom }, r, fill);
    }
}

void Surface::DrawMiniButton(const Rect& rect, float radius, wchar_t glyph, bool enabled, bool hovered,
                             const Theme& theme, bool pressed) {
    Rect drawRc = rect;
    if (enabled && pressed) {
        drawRc = { rect.left + 1.0f, rect.top + 1.0f, rect.right - 1.0f, rect.bottom - 1.0f };
    }
    const Color fill = (enabled && pressed) ? theme.controlPressed
                     : (enabled && hovered) ? theme.controlHover
                     : theme.control;
    FillRoundRect(drawRc, radius, fill);
    StrokeRoundRect(drawRc, radius, (enabled && hovered) ? theme.borderStrong : theme.border, 1.0f);
    DrawText(std::wstring(1, glyph), drawRc, FontRole::Icon13,
             enabled ? theme.text : theme.textDisabled, Align::Center, false, false, false);
}

void Surface::DrawPillButton(const Rect& rect, float radius, const std::wstring& label, wchar_t glyph, bool primary,
                             bool hovered, bool enabled, const Theme& theme, bool pressed) {
    Rect drawRc = rect;
    if (enabled && pressed) {
        drawRc = { rect.left + 1.0f, rect.top + 1.0f, rect.right - 1.0f, rect.bottom - 1.0f };
    }
    Color fill = theme.control;
    Color border = theme.border;
    Color fg = theme.text;
    if (!enabled) {
        fill = theme.card;
        fg = theme.textDisabled;
    } else if (primary) {
        fill = pressed ? WithAlpha(theme.accent, 0.76f)
             : hovered ? WithAlpha(theme.accent, 0.90f)
             : theme.accent;
        border = theme.accent;
        fg = theme.onAccent;
    } else if (pressed) {
        fill = theme.controlPressed;
        border = theme.borderStrong;
    } else if (hovered) {
        fill = theme.controlHover;
        border = theme.borderStrong;
    }
    FillRoundRect(drawRc, radius, fill);
    if (!primary || !enabled) StrokeRoundRect(drawRc, radius, border, 1.0f);

    if (glyph != 0 && !label.empty()) {
        const float iconBox = ScaleDipF(18.0f, impl_->curDpi);
        const float pad = ScaleDipF(10.0f, impl_->curDpi);
        DrawText(std::wstring(1, glyph), { drawRc.left + pad, drawRc.top, drawRc.left + pad + iconBox, drawRc.bottom },
                 FontRole::Icon13, fg, Align::Center, false, false, false);
        DrawText(label, { drawRc.left + pad + iconBox + ScaleDipF(6.0f, impl_->curDpi), drawRc.top, drawRc.right - pad, drawRc.bottom },
                 FontRole::Body13, fg, Align::Left, true, false, false);
    } else if (glyph != 0) {
        DrawText(std::wstring(1, glyph), drawRc, FontRole::Icon13, fg, Align::Center, false, false, false);
    } else {
        DrawText(label, drawRc, primary ? FontRole::BodyBold13 : FontRole::Body13, fg, Align::Center, true, false, false);
    }
}

void Surface::DrawAreaChart(const Rect& plot, const std::vector<ChartPoint>& pts, Color stroke,
                            float strokeWidth, float topAlpha) {
    if (pts.size() < 2) return;
    DrawChartSegments(plot, { { pts, stroke } }, strokeWidth, topAlpha);
}

void Surface::DrawChartSegments(const Rect& plot, const std::vector<ChartSegment>& segments,
                                float strokeWidth, float topAlpha) {
    if (!impl_ || !impl_->rt || !g_d2dFactory || segments.empty()) return;
    const float w = plot.Width();
    const float h = plot.Height();
    if (w <= 4.0f || h <= 4.0f) return;

    auto toPt = [&](const ChartPoint& p) -> D2D1_POINT_2F {
        const float nx = std::clamp(p.x, 0.0f, 1.0f);
        const float ny = std::clamp(p.y, 0.0f, 1.0f);
        return D2D1::Point2F(plot.left + nx * w, plot.bottom - ny * h);
    };

    for (const auto& seg : segments) {
        if (seg.pts.size() < 2) continue;

        if (topAlpha > 0.0f) {
            ID2D1PathGeometry* areaGeo = nullptr;
            if (SUCCEEDED(g_d2dFactory->CreatePathGeometry(&areaGeo)) && areaGeo) {
                ID2D1GeometrySink* sink = nullptr;
                if (SUCCEEDED(areaGeo->Open(&sink)) && sink) {
                    const D2D1_POINT_2F first = toPt(seg.pts.front());
                    const D2D1_POINT_2F last = toPt(seg.pts.back());
                    sink->BeginFigure(first, D2D1_FIGURE_BEGIN_FILLED);
                    for (size_t i = 1; i < seg.pts.size(); ++i) sink->AddLine(toPt(seg.pts[i]));
                    sink->AddLine(D2D1::Point2F(last.x, plot.bottom));
                    sink->AddLine(D2D1::Point2F(first.x, plot.bottom));
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    sink->Release();

                    const D2D1_GRADIENT_STOP stops[2] = {
                        { 0.0f, ToD2D(WithAlpha(seg.color, topAlpha)) },
                        { 1.0f, ToD2D(WithAlpha(seg.color, 0.0f)) },
                    };
                    ID2D1GradientStopCollection* stopColl = nullptr;
                    if (SUCCEEDED(impl_->rt->CreateGradientStopCollection(stops, 2, &stopColl)) && stopColl) {
                        ID2D1LinearGradientBrush* grad = nullptr;
                        if (SUCCEEDED(impl_->rt->CreateLinearGradientBrush(
                                D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, plot.top),
                                                                    D2D1::Point2F(0, plot.bottom)),
                                stopColl, &grad)) && grad) {
                            impl_->rt->FillGeometry(areaGeo, grad);
                            grad->Release();
                        }
                        stopColl->Release();
                    }
                }
                areaGeo->Release();
            }
        }

        ID2D1PathGeometry* lineGeo = nullptr;
        if (SUCCEEDED(g_d2dFactory->CreatePathGeometry(&lineGeo)) && lineGeo) {
            ID2D1GeometrySink* sink = nullptr;
            if (SUCCEEDED(lineGeo->Open(&sink)) && sink) {
                sink->BeginFigure(toPt(seg.pts.front()), D2D1_FIGURE_BEGIN_HOLLOW);
                for (size_t i = 1; i < seg.pts.size(); ++i) sink->AddLine(toPt(seg.pts[i]));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                sink->Release();

                if (auto* b = impl_->Brush(seg.color)) {
                    impl_->rt->DrawGeometry(lineGeo, b, strokeWidth, impl_->roundStroke);
                }
            }
            lineGeo->Release();
        }
    }
}

}  // namespace fluent
