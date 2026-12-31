// Drawing: Direct2D + DirectWrite into a bitmap, then onto the screen with real transparency
#include "common.h"
#include <dwmapi.h>

static Com<ID2D1Factory> d2;
static Com<IDWriteFactory> dw;
static Com<ID2D1DCRenderTarget> rt;
static float S = 1;
static std::wstring fontName = L"Segoe UI";

// ---- theme ---------------------------------------------------------------
static bool sysDark = false;
void refreshTheme() {
    DWORD v = 1, n = sizeof v;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &n);
    sysDark = v == 0;
}
static bool darkNow() { return g_settings.theme == 2 || (g_settings.theme == 0 && sysDark); }
static Theme themeFor(bool dark) {
    if (dark) return {true, 0x1F2125, 0x34373E, 0xF1F2F4, 0xA4A9B3, 0x24262B, 0x2E3137, 0x4A4F59, 0x2A2D32, 0x363A41};
    return {false, 0xFAFAFB, 0xE1E4E8, 0x1C1E22, 0x646A75, 0xF4F5F7, 0xFFFFFF, 0xC3C8D0, 0xFFFFFF, 0xE9ECF0};
}
Theme theme() { return themeFor(darkNow()); }
Theme themeOf(const Look& w) { return themeFor(w.back == 0 ? darkNow() : w.back == 2); }
uint32_t mix(uint32_t a, uint32_t b, float t) {
    auto c = [&](int sh) { return (uint32_t)std::lround(lerp((float)((a >> sh) & 255), (float)((b >> sh) & 255), t)) << sh; };
    return c(16) | c(8) | c(0);
}
uint32_t onColor(uint32_t bg) {
    auto lin = [](int v) { float x = v / 255.f; return x <= .04045f ? x / 12.92f : powf((x + .055f) / 1.055f, 2.4f); };
    float L = .2126f * lin(bg >> 16 & 255) + .7152f * lin(bg >> 8 & 255) + .0722f * lin(bg & 255);
    return (1.05f / (L + .05f)) >= (L + .05f) / .06f ? 0xFFFFFF : 0x17191C;
}

// ---- surface -------------------------------------------------------------
void Surface::drop() {
    if (dc) { SelectObject(dc, old); DeleteObject(bmp); DeleteDC(dc); }
    dc = nullptr; bmp = nullptr; bits = nullptr; w = h = 0;
}
void Surface::ensure(int W, int H) {
    W = std::max(W, 1); H = std::max(H, 1);
    if (dc && W == w && H == h) return;
    drop();
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    dc = CreateCompatibleDC(nullptr);
    bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    old = SelectObject(dc, bmp);
    w = W; h = H;
}

// ---- caches --------------------------------------------------------------
struct TextKey {
    std::wstring s; int size, weight, align, lines, width;
    bool operator<(const TextKey& o) const { return std::tie(size, weight, align, lines, width, s) < std::tie(o.size, o.weight, o.align, o.lines, o.width, o.s); }
};
struct TextVal { Com<IDWriteTextLayout> l; bool trimmed = false; float h = 0; };
static std::map<TextKey, TextVal> texts;
static std::map<std::tuple<int, int, int>, Com<ID2D1Bitmap>> shadows;
static std::map<std::pair<std::wstring, int>, Com<ID2D1Bitmap>> bitmaps;
static size_t bitmapPixels = 0; // how much the scaled icons hold together
static std::map<std::wstring, ImagePtr> images;
static Com<ID2D1StrokeStyle> dash, roundCap;

namespace gfx {
static bool makeTarget() {
    shadows.clear(); bitmaps.clear();
    auto pf = D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED);
    auto p = D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE, pf, 96, 96);
    if (SUCCEEDED(d2->CreateDCRenderTarget(&p, rt.put()))) return true;
    p.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
    return SUCCEEDED(d2->CreateDCRenderTarget(&p, rt.put()));
}
bool init() {
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr, d2.putv()))) return false;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dw.putv())))) return false;
    Com<IDWriteFontCollection> fc;
    if (SUCCEEDED(dw->GetSystemFontCollection(fc.put()))) {
        for (auto f : {L"Segoe UI Variable Text", L"Segoe UI", L"Selawik", L"Noto Sans", L"Tahoma"}) {
            UINT32 i; BOOL ex = FALSE;
            if (SUCCEEDED(fc->FindFamilyName(f, &i, &ex)) && ex) { fontName = f; break; }
        }
    }
    auto sp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    d2->CreateStrokeStyle(sp, nullptr, 0, roundCap.put());
    float d[] = {4, 3};
    auto dp = D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_CAP_STYLE_FLAT, D2D1_LINE_JOIN_ROUND, 10, D2D1_DASH_STYLE_CUSTOM);
    d2->CreateStrokeStyle(dp, d, 2, dash.put());
    return makeTarget();
}
void shutdown() { texts.clear(); shadows.clear(); bitmaps.clear(); images.clear(); dash.reset(); roundCap.reset(); rt.reset(); dw.reset(); d2.reset(); }

void begin(Surface& s, float sc) {
    S = sc;
    RECT r{0, 0, s.w, s.h};
    GdiFlush();
    memset(s.bits, 0, (size_t)s.w * s.h * 4);
    rt->BindDC(s.dc, &r);
    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(0, 0, 0, 0));
    rt->SetTransform(D2D1::Matrix3x2F::Scale(sc, sc));
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
}
void end() {
    if (rt->EndDraw() == (HRESULT)D2DERR_RECREATE_TARGET) makeTarget();
    GdiFlush();
}
float scale() { return S; }
static Com<ID2D1SolidColorBrush> brush(uint32_t c, float a) {
    Com<ID2D1SolidColorBrush> b;
    rt->CreateSolidColorBrush(D2D1::ColorF(c, a), b.put());
    return b;
}
void clear(uint32_t c, float a) { rt->Clear(D2D1::ColorF(c, a)); }
void fillRound(const RectF& r, float rad, uint32_t c, float a) {
    if (a <= 0) return;
    if (rad <= 0) rt->FillRectangle(r.d2d(), brush(c, a).get());
    else rt->FillRoundedRectangle(D2D1::RoundedRect(r.d2d(), rad, rad), brush(c, a).get());
}
void strokeRound(const RectF& r, float rad, uint32_t c, float a, float w, bool dashed) {
    if (a <= 0) return;
    rt->DrawRoundedRectangle(D2D1::RoundedRect(r.inset(w / 2).d2d(), rad, rad), brush(c, a).get(), w, dashed ? dash.get() : nullptr);
}
void fillRoundGradient(const RectF& r, float rad, uint32_t top, uint32_t bot, float a) {
    D2D1_GRADIENT_STOP st[2] = {{0, D2D1::ColorF(top)}, {1, D2D1::ColorF(bot)}};
    Com<ID2D1GradientStopCollection> sc;
    Com<ID2D1LinearGradientBrush> b;
    if (FAILED(rt->CreateGradientStopCollection(st, 2, sc.put())) ||
        FAILED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({r.l, r.t}, {r.l, r.b}), sc.get(), b.put()))) { fillRound(r, rad, bot, a); return; }
    b->SetOpacity(a);
    rt->FillRoundedRectangle(D2D1::RoundedRect(r.d2d(), rad, rad), b.get());
}
void fillCircle(float x, float y, float rad, uint32_t c, float a) { rt->FillEllipse(D2D1::Ellipse({x, y}, rad, rad), brush(c, a).get()); }
void strokeCircle(float x, float y, float rad, uint32_t c, float a, float w) { rt->DrawEllipse(D2D1::Ellipse({x, y}, rad, rad), brush(c, a).get(), w); }
void line(float x1, float y1, float x2, float y2, uint32_t c, float a, float w) { rt->DrawLine({x1, y1}, {x2, y2}, brush(c, a).get(), w, roundCap.get()); }
void clip(const RectF& r) { rt->PushAxisAlignedClip(r.d2d(), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE); }
void unclip() { rt->PopAxisAlignedClip(); }

// a frame between two rounded rectangles, so a transparent wallet shows no colour behind its icons
static void addRounded(ID2D1GeometrySink* k, const RectF& r, float rad) {
    rad = std::max(0.f, std::min({rad, r.w() / 2, r.h() / 2}));
    float c = rad * .44772f; // distance of the curve's control points from the corner
    k->BeginFigure({r.l + rad, r.t}, D2D1_FIGURE_BEGIN_FILLED);
    k->AddLine({r.r - rad, r.t});
    k->AddBezier({{r.r - c, r.t}, {r.r, r.t + c}, {r.r, r.t + rad}});
    k->AddLine({r.r, r.b - rad});
    k->AddBezier({{r.r, r.b - c}, {r.r - c, r.b}, {r.r - rad, r.b}});
    k->AddLine({r.l + rad, r.b});
    k->AddBezier({{r.l + c, r.b}, {r.l, r.b - c}, {r.l, r.b - rad}});
    k->AddLine({r.l, r.t + rad});
    k->AddBezier({{r.l, r.t + c}, {r.l + c, r.t}, {r.l + rad, r.t}});
    k->EndFigure(D2D1_FIGURE_END_CLOSED);
}
void ring(const RectF& o, float r1, const RectF& in, float r2, uint32_t top, uint32_t bot, float a) {
    if (a <= 0) return;
    Com<ID2D1PathGeometry> g; Com<ID2D1GeometrySink> k;
    if (FAILED(d2->CreatePathGeometry(g.put())) || FAILED(g->Open(k.put()))) return;
    k->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
    addRounded(k.get(), o, r1);
    if (in.w() > 0 && in.h() > 0) addRounded(k.get(), in, r2);
    if (FAILED(k->Close())) return;
    D2D1_GRADIENT_STOP st[2] = {{0, D2D1::ColorF(top)}, {1, D2D1::ColorF(bot)}};
    Com<ID2D1GradientStopCollection> sc; Com<ID2D1LinearGradientBrush> b;
    if (SUCCEEDED(rt->CreateGradientStopCollection(st, 2, sc.put())) &&
        SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({o.l, o.t}, {o.l, o.b}), sc.get(), b.put()))) { b->SetOpacity(a); rt->FillGeometry(g.get(), b.get()); }
    else rt->FillGeometry(g.get(), brush(bot, a).get());
}

// soft shadow, drawn as nine stretched pieces of one small bitmap; the part under the shape itself is left out
void shadow(const RectF& r0, float rad, float blur, float dy, float a) {
    if (a <= 0) return;
    int R = std::max(1, (int)std::lround(rad * S)), B = std::max(1, (int)std::lround(blur * S)), Y = (int)std::lround(dy * S);
    int pad = B + Y, c = pad + std::max(R, B) + B + Y, N = 2 * c + 1;
    auto key = std::make_tuple(R, B, Y);
    if (!shadows.count(key)) {
        if (shadows.size() > 48) shadows.clear();
        std::vector<uint32_t> px((size_t)N * N);
        float h = N / 2.f - pad; // half size of the shape, centred in the bitmap
        auto dist = [&](float x, float y) { // distance to the edge of the shape, negative inside
            float qx = fabsf(x - N / 2.f) - (h - R), qy = fabsf(y - N / 2.f) - (h - R);
            return std::min(std::max(qx, qy), 0.f) + hypotf(std::max(qx, 0.f), std::max(qy, 0.f)) - R;
        };
        for (int y = 0; y < N; ++y) for (int x = 0; x < N; ++x) {
            float v = 1 - smooth(-(float)B, (float)B, dist(x + .5f, y + .5f - Y));
            float cut = smooth(-1.6f, -.4f, dist(x + .5f, y + .5f));
            px[(size_t)y * N + x] = (uint32_t)std::lround(v * v * cut * 255) << 24;
        }
        auto bp = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        Com<ID2D1Bitmap> nb;
        if (FAILED(rt->CreateBitmap(D2D1::SizeU(N, N), px.data(), N * 4, bp, nb.put()))) return;
        shadows[key] = nb;
    }
    Com<ID2D1Bitmap> b = shadows[key];
    // whole pixels, so the pieces meet without seams
    float L = std::round(r0.l * S) - pad, T = std::round(r0.t * S) - pad, RR = std::round(r0.r * S) + pad, BB = std::round(r0.b * S) + pad;
    float cw = std::min((float)c, floorf((RR - L) / 2)), ch = std::min((float)c, floorf((BB - T) / 2));
    float dx[4] = {L, L + cw, RR - cw, RR}, dyv[4] = {T, T + ch, BB - ch, BB};
    float sx[4] = {0, cw, N - cw, (float)N}, sy[4] = {0, ch, N - ch, (float)N};
    D2D1_MATRIX_3X2_F old;
    rt->GetTransform(&old);
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    for (int y = 0; y < 3; ++y) for (int x = 0; x < 3; ++x) {
        auto d = D2D1::RectF(dx[x], dyv[y], dx[x + 1], dyv[y + 1]);
        auto s = D2D1::RectF(sx[x], sy[y], sx[x + 1], sy[y + 1]);
        if (x == 1) { s.left = (float)c; s.right = c + 1.f; } // the middle pieces are one stretched pixel
        if (y == 1) { s.top = (float)c; s.bottom = c + 1.f; }
        if (d.right > d.left && d.bottom > d.top) rt->DrawBitmap(b.get(), &d, a, D2D1_BITMAP_INTERPOLATION_MODE_NEAREST_NEIGHBOR, &s);
    }
    rt->SetTransform(old);
}

// ---- text ----------------------------------------------------------------
static bool rightToLeft(const std::wstring& s) { // decided by the first letter, as Windows does
    for (wchar_t c : s) {
        if ((c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFC)) return true;
        if (IsCharAlphaW(c)) return false;
    }
    return false;
}
static Com<IDWriteTextLayout> layout(const std::wstring& s, float w, const TextStyle& st, bool wrap) {
    static std::map<std::pair<int, int>, Com<IDWriteTextFormat>> formats;
    auto& f = formats[{(int)std::lround(st.size * 4), st.weight}];
    if (!f) dw->CreateTextFormat(fontName.c_str(), nullptr, (DWRITE_FONT_WEIGHT)st.weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, st.size, L"", f.put());
    Com<IDWriteTextLayout> l;
    if (!f || FAILED(dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), f.get(), w, 10000, l.put()))) return l;
    l->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
    bool rtl = rightToLeft(s);
    if (rtl) l->SetReadingDirection(DWRITE_READING_DIRECTION_RIGHT_TO_LEFT);
    l->SetTextAlignment(st.align == Align::Center ? DWRITE_TEXT_ALIGNMENT_CENTER : rtl ? DWRITE_TEXT_ALIGNMENT_TRAILING : DWRITE_TEXT_ALIGNMENT_LEADING);
    float lh = std::round(st.size * 1.33f);
    l->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM, lh, std::round(lh * .79f));
    return l;
}
static bool fits(IDWriteTextLayout* l, float w, int lines) {
    if (!l) return true;
    DWRITE_TEXT_METRICS m{};
    l->GetMetrics(&m);
    if ((int)m.lineCount > lines) return false;
    if (m.width > w + .5f) return false;
    if (lines > 1) { // one long word that can't wrap
        float mw = 0;
        l->DetermineMinWidth(&mw);
        if (m.lineCount == 1 && mw > w + .5f) return false;
    }
    return true;
}
static TextVal& get(const std::wstring& s, float w, const TextStyle& st) {
    TextKey k{s, (int)std::lround(st.size * 4), st.weight, (int)st.align, st.maxLines, (int)std::lround(w * 4)};
    auto it = texts.find(k);
    if (it != texts.end()) return it->second;
    if (texts.size() > 600) texts.clear();
    TextVal v;
    bool wrap = st.maxLines > 1;
    v.l = layout(s, w, st, wrap);
    if (!fits(v.l.get(), w, st.maxLines)) {
        v.trimmed = true;
        size_t lo = 0, hi = s.size();
        while (lo < hi) { // longest beginning that still fits with "..."
            size_t mid = (lo + hi + 1) / 2;
            std::wstring c = s.substr(0, mid);
            while (!c.empty() && (c.back() == ' ' || c.back() == '-' || c.back() == ',')) c.pop_back();
            auto l = layout(c + L"\x2026", w, st, wrap);
            if (fits(l.get(), w, st.maxLines)) lo = mid; else hi = mid - 1;
        }
        if (lo && IS_HIGH_SURROGATE(s[lo - 1])) --lo;
        std::wstring c = s.substr(0, lo);
        while (!c.empty() && (c.back() == ' ' || c.back() == '-' || c.back() == ',')) c.pop_back();
        v.l = layout(c + L"\x2026", w, st, wrap);
    }
    if (v.l) { DWRITE_TEXT_METRICS m{}; v.l->GetMetrics(&m); v.h = m.height; }
    return texts[k] = v;
}
void text(const std::wstring& s, const RectF& box, const TextStyle& st, uint32_t c, float a, bool vc) {
    if (a <= 0 || s.empty()) return;
    auto& v = get(s, box.w(), st);
    if (!v.l) return;
    float y = vc ? box.t + (box.h() - v.h) / 2 : box.t;
    rt->DrawTextLayout({box.l, std::round(y * S) / S}, v.l.get(), brush(c, a).get());
}
void textHalo(const std::wstring& s, const RectF& box, const TextStyle& st, float a) {
    if (a <= 0) return;
    auto& v = get(s, box.w(), st);
    if (!v.l) return;
    static const float o[][3] = {{0, 1, .55f}, {0, 0, .25f}, {-1, 0, .16f}, {1, 0, .16f}, {-1, 1, .16f}, {1, 1, .16f}, {0, 2, .22f}, {0, -1, .10f}, {-1, 2, .08f}, {1, 2, .08f}};
    for (auto& p : o) rt->DrawTextLayout({box.l + p[0], box.t + p[1]}, v.l.get(), brush(0x000000, p[2] * a).get());
    rt->DrawTextLayout({box.l, box.t}, v.l.get(), brush(0xFFFFFF, a).get());
}
float textWidth(const std::wstring& s, const TextStyle& st) {
    auto l = layout(s, 10000, {st.size, st.weight, Align::Left, 1}, false);
    DWRITE_TEXT_METRICS m{};
    if (l) l->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}
bool textTrimmed(const std::wstring& s, float w, const TextStyle& st) { return get(s, w, st).trimmed; }

// ---- icons ---------------------------------------------------------------
// area-average downscale keeps small icons sharp and clean
static std::vector<uint32_t> resample(const Image& m, int n) {
    std::vector<uint32_t> o((size_t)n * n);
    float k = (float)m.w / n;
    if (k < 1) k = 1;
    for (int y = 0; y < n; ++y) for (int x = 0; x < n; ++x) {
        float x0 = (float)x * m.w / n, x1 = x0 + (float)m.w / n, y0 = (float)y * m.h / n, y1 = y0 + (float)m.h / n;
        if (m.w < n) { // enlarge: bilinear
            float fx = clampf((x + .5f) * m.w / n - .5f, 0, m.w - 1.f), fy = clampf((y + .5f) * m.h / n - .5f, 0, m.h - 1.f);
            int ix = std::min((int)fx, m.w - 2 < 0 ? 0 : m.w - 2), iy = std::min((int)fy, m.h - 2 < 0 ? 0 : m.h - 2);
            float ax = fx - ix, ay = fy - iy; uint32_t r = 0;
            int jx = std::min(ix + 1, m.w - 1), jy = std::min(iy + 1, m.h - 1);
            for (int c = 0; c < 32; c += 8) {
                auto g = [&](int X, int Y) { return (float)(m.px[(size_t)Y * m.w + X] >> c & 255); };
                float v = lerp(lerp(g(ix, iy), g(jx, iy), ax), lerp(g(ix, jy), g(jx, jy), ax), ay);
                r |= (uint32_t)std::lround(v) << c;
            }
            o[(size_t)y * n + x] = r;
            continue;
        }
        float s[4] = {}, tot = 0;
        for (int Y = (int)y0; Y < std::min(m.h, (int)ceilf(y1)); ++Y) {
            float wy = std::min(y1, Y + 1.f) - std::max(y0, (float)Y);
            for (int X = (int)x0; X < std::min(m.w, (int)ceilf(x1)); ++X) {
                float w = wy * (std::min(x1, X + 1.f) - std::max(x0, (float)X));
                if (w <= 0) continue;
                uint32_t p = m.px[(size_t)Y * m.w + X];
                for (int c = 0; c < 4; ++c) s[c] += w * (p >> (c * 8) & 255);
                tot += w;
            }
        }
        uint32_t r = 0;
        if (tot > 0) for (int c = 0; c < 4; ++c) r |= (uint32_t)std::min(255L, std::lround(s[c] / tot)) << (c * 8);
        o[(size_t)y * n + x] = r;
    }
    return o;
}
void image(const std::wstring& key, const RectF& r, float a, float cacheSize) {
    auto it = images.find(key);
    if (a <= 0 || it == images.end() || !it->second || !it->second->w) return;
    int n = std::max(1, (int)std::lround((cacheSize > 0 ? cacheSize : r.w()) * S));
    if (bitmapPixels > 6u << 20) { bitmaps.clear(); bitmapPixels = 0; } // resizing makes many sizes; start again now and then
    auto& b = bitmaps[{key, n}];
    if (!b) {
        auto px = resample(*it->second, n);
        bitmapPixels += (size_t)n * n;
        auto bp = D2D1::BitmapProperties(D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
        if (FAILED(rt->CreateBitmap(D2D1::SizeU(n, n), px.data(), n * 4, bp, b.put()))) return;
    }
    RectF d = r;
    if (std::lround(r.w() * S) == n) { // at rest: sit on whole pixels
        d.l = std::round(r.l * S) / S; d.t = std::round(r.t * S) / S; d.r = d.l + n / S; d.b = d.t + n / S;
    }
    auto dr = d.d2d();
    rt->DrawBitmap(b.get(), &dr, a, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
}
void present(HWND h, Surface& s, POINT pos) {
    SIZE sz{s.w, s.h};
    POINT z{0, 0};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(h, nullptr, &pos, &sz, s.dc, &z, 0, &bf, ULW_ALPHA);
}
} // namespace gfx

void iconStore(const std::wstring& key, ImagePtr img) {
    images[key] = img;
    for (auto it = bitmaps.lower_bound({key, 0}); it != bitmaps.end() && it->first.first == key;) it = bitmaps.erase(it);
}
ImagePtr iconGet(const std::wstring& key) { auto it = images.find(key); return it == images.end() ? nullptr : it->second; }
bool iconReady(const std::wstring& key) { return images.count(key) != 0; }
void iconForget(const std::wstring& key) {
    images.erase(key);
    for (auto it = bitmaps.lower_bound({key, 0}); it != bitmaps.end() && it->first.first == key;) it = bitmaps.erase(it);
}

// ---- tooltip -------------------------------------------------------------
void Tip::set(HWND owner, const std::wstring& t, float s) {
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V1_SIZE; ti.hwnd = owner; ti.uId = 1; ti.hinst = g_inst;
    GetClientRect(owner, &ti.rect);
    if (!h) {
        if (t.empty()) return;
        h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, owner, nullptr, g_inst, nullptr);
        ti.uFlags = TTF_SUBCLASS; ti.lpszText = (LPWSTR)L"";
        SendMessageW(h, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        SendMessageW(h, TTM_SETMAXTIPWIDTH, 0, (LPARAM)(320 * s));
        SendMessageW(h, TTM_SETDELAYTIME, TTDT_INITIAL, 350);
        ti.uFlags = 0;
    }
    if (text == t) return;
    text = t;
    ti.lpszText = (LPWSTR)text.c_str();
    SendMessageW(h, TTM_POP, 0, 0);
    SendMessageW(h, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
    SendMessageW(h, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
}

// ---- small signs, drawn as lines so they stay sharp at every size --------
void drawGlyph(Glyph g, float x, float y, uint32_t c, float a, bool on) {
    using namespace gfx;
    const float w = 1.6f;
    auto L = [&](float x1, float y1, float x2, float y2, float t = 1.6f) { line(x + x1, y + y1, x + x2, y + y2, c, a, t); };
    auto box = [&](float l, float t, float s) { strokeRound(rectWH(x + l, y + t, s, s), 1.6f, c, a, 1.4f); };
    switch (g) {
    case Glyph::Programs: box(-8, -8, 7); box(1, -8, 7); box(-8, 1, 7); L(4.5f, 1.5f, 4.5f, 7.5f); L(1.5f, 4.5f, 7.5f, 4.5f); break;
    case Glyph::Folder: L(-8, 6, -8, -6); L(-8, -6, -2.5f, -6); L(-2.5f, -6, -.5f, -3.5f); L(-.5f, -3.5f, 8, -3.5f); L(8, -3.5f, 8, 6); L(8, 6, -8, 6); break;
    case Glyph::File: L(-5.5f, -8, 2, -8); L(2, -8, 5.5f, -4.5f); L(5.5f, -4.5f, 5.5f, 8); L(5.5f, 8, -5.5f, 8); L(-5.5f, 8, -5.5f, -8); L(2, -8, 2, -4.5f, 1.2f); L(2, -4.5f, 5.5f, -4.5f, 1.2f); break;
    case Glyph::Rename: L(-6, 4, 4, -6, w); L(4, -6, 6.5f, -3.5f, w); L(6.5f, -3.5f, -3.5f, 6.5f, w); L(-3.5f, 6.5f, -7, 7.5f, w); L(-7, 7.5f, -6, 4, w); break;
    case Glyph::Remove: L(-7, -5, 7, -5); L(-2.5f, -7.5f, 2.5f, -7.5f); L(-5.2f, -5, -4.4f, 7.5f); L(5.2f, -5, 4.4f, 7.5f); L(-4.4f, 7.5f, 4.4f, 7.5f); L(-1.7f, -2, -1.5f, 4.5f, 1.2f); L(1.7f, -2, 1.5f, 4.5f, 1.2f); break;
    case Glyph::Sort: L(-8, -5.5f, 0, -5.5f); L(-8, 0, -2, 0); L(-8, 5.5f, -4.5f, 5.5f); L(5, -7, 5, 7); L(5, 7, 2, 4); L(5, 7, 8, 4); break;
    case Glyph::Look:
        L(-8, -5, 8, -5, 1.4f); L(-8, 0, 8, 0, 1.4f); L(-8, 5, 8, 5, 1.4f);
        fillCircle(x + 3, y - 5, 2.6f, c, a); fillCircle(x - 3.5f, y, 2.6f, c, a); fillCircle(x + 1, y + 5, 2.6f, c, a); break;
    case Glyph::Pin:
        L(-4, -7.5f, 4, -7.5f); L(-2.6f, -7.5f, -2.6f, -1.5f); L(2.6f, -7.5f, 2.6f, -1.5f); L(-5.5f, -1.2f, 5.5f, -1.2f); L(0, -1.2f, 0, 7.5f);
        if (on) fillRound({x - 2.6f, y - 7, x + 2.6f, y - 1.5f}, 0, c, a);
        break;
    case Glyph::Close: L(-4.8f, -4.8f, 4.8f, 4.8f); L(-4.8f, 4.8f, 4.8f, -4.8f); break;
    case Glyph::More: for (int i = -1; i <= 1; ++i) fillCircle(x + i * 5.5f, y, 1.6f, c, a); break;
    case Glyph::Search: strokeCircle(x - 1.5f, y - 1.5f, 5, c, a, 1.6f); L(2.3f, 2.3f, 6.5f, 6.5f, 1.8f); break;
    case Glyph::Gear:
        strokeCircle(x, y, 4.6f, c, a, 1.5f);
        for (int i = 0; i < 8; ++i) { float k = i * .7853982f; L(cosf(k) * 5.6f, sinf(k) * 5.6f, cosf(k) * 7.8f, sinf(k) * 7.8f, 2); }
        fillCircle(x, y, 1.6f, c, a); break;
    case Glyph::Plus: L(-5.5f, 0, 5.5f, 0, 1.8f); L(0, -5.5f, 0, 5.5f, 1.8f); break;
    case Glyph::OpenAll: L(-6, -7, -6, 7); L(-6, -7, 1, 0); L(1, 0, -6, 7); L(1, -7, 1, -3.5f); L(1, -7, 8, 0); L(8, 0, 1, 7); L(1, 7, 1, 3.5f); break;
    case Glyph::Undo: L(-7, -2, 3, -2); L(3, -2, 6.5f, 1.5f); L(6.5f, 1.5f, 3, 5); L(3, 5, -2, 5); L(-7, -2, -3.5f, -5.5f); L(-7, -2, -3.5f, 1.5f); break;
    }
}
