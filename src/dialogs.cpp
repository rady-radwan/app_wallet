// The windows with a title bar: new/edit wallet, rename, program list, questions
#include "common.h"
#include <dwmapi.h>
#include <process.h>
#include <commdlg.h>

static int openCount = 0;
bool anyDialogOpen() { return openCount > 0; }

enum { ID_OK = 1, ID_CANCEL = 2, ID_BROWSE = 3, ID_CHECK = 4, ID_UNDO = 5, ID_TOALL = 6, ID_BTN = 10, ID_CLEAROUT = 20, ID_SHOWNAME = 21,
       ID_SLIDER = 50, ID_COLOR = 100, ID_SIZE = 200, ID_BACK = 220, ID_SIDE = 300, ID_ROW = 1000 };

static std::wstring trimmed(std::wstring t) {
    while (!t.empty() && iswspace(t.back())) t.pop_back();
    size_t i = 0;
    while (i < t.size() && iswspace(t[i])) ++i;
    return t.substr(i);
}

struct Dlg {
    HWND h = nullptr, edit = nullptr;
    Surface surf;
    float s = 1, W = 0, H = 0;
    std::wstring hint;       // shown in the text box while it is empty
    HFONT font = nullptr;
    HBRUSH fieldBr = nullptr;
    struct Hot { int id; RectF r; bool tab; bool on; };
    std::vector<Hot> hots;
    int hot = 0, down = 0, focus = 0;
    bool keys = false;       // last used with the keyboard: show where the focus is
    bool showFocus(int id) const { return keys && focus == id && GetFocus() == h; }
    bool track = false;
    RectF field{};
    struct Slider { int id; RectF r; float lo, hi, val; std::wstring text; };
    std::vector<Slider> sliders;
    int sliding = 0;
    bool big = false, dbl = false; // big: a normal window that can be resized and minimised
    float minW = 0, minH = 0;

    virtual ~Dlg() { if (font) DeleteObject(font); if (fieldBr) DeleteObject(fieldBr); }
    virtual void layout() = 0;
    virtual void paint() = 0;
    virtual void command(int id) = 0;
    virtual void edited() {}
    virtual bool key(WPARAM) { return false; }
    virtual void wheel(float) {}
    virtual void drag(float, float) {}
    virtual bool grab(float, float) { return false; }
    virtual void done() {}
    virtual void slid(int, float) {}   // a slider was moved
    virtual void released() {}
    virtual bool arrow(int) { return false; }
    virtual void dropped(float, float) {}
    virtual void context(float, float) {}
    virtual void left() {}             // another window became active

    void slideTo(int id, float x) {
        for (auto& q : sliders) if (q.id == id) { float v = lerp(q.lo, q.hi, clampf((x - q.r.l - 8) / (q.r.w() - 16), 0, 1)); slid(id, v); return; }
    }
    void slider(const Slider& q, uint32_t color);
    void segment(int id, const std::wstring& label, bool on, uint32_t color);
    void tick(int id, const std::wstring& label, bool on, uint32_t color);

    void create(const std::wstring& title, float w, float ht, HMONITOR mon, const wchar_t* text, const wchar_t* cue);
    void placeEdit();
    void redraw() { if (h) { layout(); InvalidateRect(h, nullptr, FALSE); } }
    std::wstring editText() const { std::wstring t(GetWindowTextLengthW(edit), 0); GetWindowTextW(edit, t.data(), (int)t.size() + 1); return t; }
    const Hot* find(int id) const { for (auto& x : hots) if (x.id == id) return &x; return nullptr; }
    int at(float x, float y) const { for (auto& q : hots) if (q.on && q.r.has(x, y)) return q.id; return 0; }
    void tab(bool back);
    void button(int id, const std::wstring& label, bool primary, uint32_t color);
    void drawField();
    void close() { DestroyWindow(h); }
};

static LRESULT CALLBACK editProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
    auto d = (Dlg*)ref;
    if (m == WM_KEYDOWN) {
        if (wp == VK_RETURN) { if (!d->key(wp)) d->command(ID_OK); return 0; }
        if (wp == VK_ESCAPE) { d->command(ID_CANCEL); return 0; }
        if (wp == VK_TAB) { d->tab(GetKeyState(VK_SHIFT) < 0); return 0; }
        if (wp == 'A' && GetKeyState(VK_CONTROL) < 0) { SendMessageW(h, EM_SETSEL, 0, -1); return 0; }
        if ((wp == VK_UP || wp == VK_DOWN || wp == VK_PRIOR || wp == VK_NEXT) && d->key(wp)) return 0;
    }
    if (m == WM_CHAR && (wp == L'\r' || wp == L'\t' || wp == 27 || wp == 1)) return 0;
    if (m == WM_MOUSEWHEEL) return SendMessageW(d->h, m, wp, lp);
    if (m == WM_SETFOCUS) { d->focus = 0; InvalidateRect(d->h, nullptr, FALSE); }
    if (m == WM_KILLFOCUS) InvalidateRect(d->h, nullptr, FALSE);
    if (m == WM_PAINT && !d->hint.empty() && !GetWindowTextLengthW(h)) { // Windows' own hint text is hard to read on dark
        LRESULT r = DefSubclassProc(h, m, wp, lp);
        HDC dc = GetDC(h);
        auto o = SelectObject(dc, d->font);
        RECT q; GetClientRect(h, &q);
        q.left += (LONG)std::lround(2 * d->s);
        uint32_t c = theme().dim;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(c >> 16 & 255, c >> 8 & 255, c & 255));
        DrawTextW(dc, d->hint.c_str(), -1, &q, DT_SINGLELINE | DT_LEFT | DT_TOP | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, o);
        ReleaseDC(h, dc);
        return r;
    }
    return DefSubclassProc(h, m, wp, lp);
}
void Dlg::tab(bool back) {
    keys = true;
    std::vector<int> o;
    bool typing = edit && IsWindowVisible(edit);
    if (typing) o.push_back(0);
    for (auto& q : hots) if (q.tab && q.on) o.push_back(q.id);
    if (o.empty()) return;
    size_t i = 0;
    for (size_t k = 0; k < o.size(); ++k) if (o[k] == focus) i = k;
    if (focus == 0 && !typing) i = back ? 0 : o.size() - 1;
    focus = o[(i + (back ? o.size() - 1 : 1)) % o.size()];
    if (focus == 0 && typing) { SetFocus(edit); SendMessageW(edit, EM_SETSEL, 0, -1); }
    else SetFocus(h);
    InvalidateRect(h, nullptr, FALSE);
}
void Dlg::placeEdit() {
    if (!edit) return;
    if (font) DeleteObject(font);
    font = CreateFontW(-(int)std::lround(14 * s), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    SendMessageW(edit, WM_SETFONT, (WPARAM)font, TRUE);
    HDC dc = GetDC(edit);
    auto o = SelectObject(dc, font);
    TEXTMETRICW tm;
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, o);
    ReleaseDC(edit, dc);
    int y = (int)std::lround(field.cy() * s - tm.tmHeight / 2.f);
    SetWindowPos(edit, nullptr, (int)(field.l * s), y, (int)(field.w() * s), tm.tmHeight + 1, SWP_NOZORDER | SWP_NOACTIVATE);
}
void Dlg::drawField() {
    Theme t = theme();
    bool f = GetFocus() == edit;
    RectF r = field.inset(-11, -8);
    gfx::fillRound(r, 7, t.field);
    gfx::strokeRound(r, 7, f ? (t.dark ? 0x7FA5F0 : 0x2F5BB7) : t.fieldLine, 1, f ? 1.8f : 1);
}
void Dlg::button(int id, const std::wstring& label, bool primary, uint32_t color) {
    auto q = find(id);
    if (!q) return;
    Theme t = theme();
    bool ho = hot == id, dn = down == id && ho;
    if (primary) {
        uint32_t c = !q->on ? mix(t.window, t.dark ? 0xFFFFFF : 0x000000, .12f) : dn ? mix(color, 0, .15f) : ho ? mix(color, 0xFFFFFF, .12f) : color;
        gfx::fillRound(q->r, 7, c);
        gfx::text(label, q->r, {13, 600, Align::Center, 1}, q->on ? onColor(color) : t.dim, 1, true);
    } else {
        gfx::fillRound(q->r, 7, dn ? mix(t.row, t.dark ? 0xFFFFFF : 0, .08f) : ho ? t.rowHot : t.row);
        gfx::strokeRound(q->r, 7, t.fieldLine, .9f, 1);
        gfx::text(label, q->r, {13, 400, Align::Center, 1}, t.text, 1, true);
    }
    if (showFocus(id)) gfx::strokeRound(q->r.inset(-3), 9, t.text, .85f, 1.6f);
}
void Dlg::slider(const Slider& q, uint32_t c) {
    Theme t = theme();
    float y = q.r.cy(), k = q.r.l + 8 + (q.r.w() - 16) * clampf((q.val - q.lo) / (q.hi - q.lo), 0, 1);
    gfx::fillRound({q.r.l + 4, y - 2, q.r.r - 4, y + 2}, 2, t.fieldLine);
    gfx::fillRound({q.r.l + 4, y - 2, k, y + 2}, 2, c);
    gfx::fillCircle(k, y, hot == q.id || sliding == q.id ? 8.5f : 7.5f, c);
    gfx::fillCircle(k, y, 3, onColor(c));
    if (showFocus(q.id)) gfx::strokeRound(q.r.inset(-2, -1), 8, t.text, .85f, 1.6f);
    gfx::text(q.text, {q.r.r + 8, q.r.t, q.r.r + 64, q.r.b}, {12.5f, 400, Align::Left, 1}, t.dim, 1, true);
}
void Dlg::segment(int id, const std::wstring& label, bool on, uint32_t c) {
    auto q = find(id);
    if (!q) return;
    Theme t = theme();
    gfx::fillRound(q->r, 7, on ? c : hot == id ? t.rowHot : t.row);
    if (!on) gfx::strokeRound(q->r, 7, t.fieldLine, .9f, 1);
    gfx::text(label, q->r, {12.5f, on ? 600 : 400, Align::Center, 1}, on ? onColor(c) : t.text, 1, true);
    if (showFocus(id)) gfx::strokeRound(q->r.inset(-3), 9, t.text, .85f, 1.6f);
}
void Dlg::tick(int id, const std::wstring& label, bool on, uint32_t c) {
    auto q = find(id);
    if (!q) return;
    Theme t = theme();
    RectF b = rectWH(q->r.l + 3, q->r.cy() - 8, 16, 16);
    if (on) {
        uint32_t k = onColor(c);
        gfx::fillRound(b, 4, c);
        gfx::line(b.l + 4, b.t + 8.5f, b.l + 7, b.t + 11.5f, k, 1, 1.8f);
        gfx::line(b.l + 7, b.t + 11.5f, b.l + 12, b.t + 5, k, 1, 1.8f);
    } else { gfx::fillRound(b, 4, t.field); gfx::strokeRound(b, 4, t.dim, 1, 1.2f); }
    gfx::text(label, {b.r + 8, q->r.t, q->r.r, q->r.b}, {13, 400, Align::Left, 1}, t.text, 1, true);
    if (showFocus(id)) gfx::strokeRound(q->r, 6, t.text, .85f, 1.6f);
}
static LRESULT CALLBACK dlgProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto d = (Dlg*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!d) return DefWindowProcW(h, m, wp, lp);
    float x = GET_X_LPARAM(lp) / d->s, y = GET_Y_LPARAM(lp) / d->s;
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r; GetClientRect(h, &r);
        d->surf.ensure(r.right, r.bottom);
        gfx::begin(d->surf, d->s);
        gfx::clear(theme().window, 1);
        d->paint();
        gfx::end();
        BitBlt(dc, 0, 0, r.right, r.bottom, d->surf.dc, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT: {
        Theme t = theme();
        auto cr = [](uint32_t c) { return RGB(c >> 16 & 255, c >> 8 & 255, c & 255); };
        SetTextColor((HDC)wp, cr(t.text));
        SetBkColor((HDC)wp, cr(t.field));
        if (d->fieldBr) DeleteObject(d->fieldBr);
        d->fieldBr = CreateSolidBrush(cr(t.field));
        return (LRESULT)d->fieldBr;
    }
    case WM_COMMAND: if (HIWORD(wp) == EN_CHANGE) { if (d->edit) InvalidateRect(d->edit, nullptr, TRUE); d->edited(); InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_ACTIVATE: if (LOWORD(wp) == WA_INACTIVE) { d->left(); return 0; } if (LOWORD(wp) != WA_INACTIVE && d->edit && IsWindowVisible(d->edit) && !d->focus) { SetFocus(d->edit); return 0; } break;
    case WM_MOUSEMOVE: {
        if (!d->track) { TRACKMOUSEEVENT e{sizeof e, TME_LEAVE, h, 0}; d->track = TrackMouseEvent(&e); }
        if (d->sliding) { d->slideTo(d->sliding, x); return 0; }
        if (d->down < 0) { d->drag(x, y); return 0; }
        int i = d->at(x, y);
        if (i != d->hot) { d->hot = i; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_MOUSELEAVE: d->track = false; if (d->hot) { d->hot = 0; InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        d->keys = false;
        d->dbl = m == WM_LBUTTONDBLCLK;
        SetCapture(h);
        for (auto& q : d->sliders) if (q.r.inset(-4, -2).has(x, y)) {
            int id = q.id;
            d->sliding = d->focus = id;
            SetFocus(h);
            d->slideTo(id, x);
            return 0;
        }
        if (d->grab(x, y)) { d->down = -1; return 0; }
        d->hot = d->down = d->at(x, y);
        if (d->edit && d->field.inset(-11, -8).has(x, y)) SetFocus(d->edit);
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_LBUTTONUP: {
        int i = d->down;
        d->down = 0;
        if (i < 0) { ReleaseCapture(); d->dropped(x, y); return 0; }
        if (d->sliding) { d->sliding = 0; ReleaseCapture(); d->released(); InvalidateRect(h, nullptr, FALSE); return 0; }
        ReleaseCapture();
        InvalidateRect(h, nullptr, FALSE);
        if (i > 0 && d->at(x, y) == i) d->command(i);
        return 0;
    }
    case WM_RBUTTONUP: d->context(x, y); return 0;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED || !d->big) return 0;
        d->W = LOWORD(lp) / d->s; d->H = HIWORD(lp) / d->s;
        d->layout(); d->placeEdit();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    case WM_GETMINMAXINFO:
        if (d->big) { auto i = (MINMAXINFO*)lp; i->ptMinTrackSize = {(LONG)(d->minW * d->s) + 16, (LONG)(d->minH * d->s) + 39}; }
        return 0;
    case WM_MOUSEWHEEL: d->wheel(GET_WHEEL_DELTA_WPARAM(wp) / 120.f); return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) d->command(ID_CANCEL);
        else if (wp == VK_TAB) d->tab(GetKeyState(VK_SHIFT) < 0);
        else if ((wp == VK_RETURN || wp == VK_SPACE) && d->focus > 0) d->command(d->focus);
        else if (wp == VK_RETURN) d->command(ID_OK);
        else if ((wp == VK_LEFT || wp == VK_RIGHT) && d->arrow(wp == VK_RIGHT ? 1 : -1)) {}
        else if ((wp == VK_LEFT || wp == VK_RIGHT) && d->focus > 0) { // move inside a group (colours, sizes, buttons)
            int n = d->focus + (wp == VK_RIGHT ? 1 : -1);
            if (d->find(n) && d->find(n)->on && (d->focus >= ID_COLOR)) { d->focus = n; d->command(n); }
        } else d->key(wp);
        return 0;
    case WM_DPICHANGED: {
        d->s = LOWORD(wp) / 96.f;
        auto r = (RECT*)lp;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        d->layout(); d->placeEdit();
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_CLOSE: d->command(ID_CANCEL); return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        RevokeDragDrop(h);
        --openCount;
        d->h = nullptr;
        d->done();
        return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}
void Dlg::create(const std::wstring& title, float w, float ht, HMONITOR mon, const wchar_t* text, const wchar_t* cue) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW c{sizeof c};
        c.style = CS_DBLCLKS;
        c.lpfnWndProc = dlgProc; c.hInstance = g_inst; c.lpszClassName = L"AppWalletDialog";
        c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        c.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
        RegisterClassExW(&c);
        reg = true;
    }
    closePanels();
    if (!mon) { POINT p; GetCursorPos(&p); mon = MonitorFromPoint(p, MONITOR_DEFAULTTOPRIMARY); }
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(mon, &mi);
    s = scaleOf(mon);
    W = w; H = std::min(ht, (mi.rcWork.bottom - mi.rcWork.top) / s - 60);
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | (big ? WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX : 0);
    RECT r{0, 0, (LONG)std::lround(W * s), (LONG)std::lround(H * s)};
    typedef BOOL(WINAPI * A)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static A adj = (A)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi");
    if (!adj || !adj(&r, st, FALSE, WS_EX_APPWINDOW, (UINT)std::lround(s * 96))) AdjustWindowRectEx(&r, st, FALSE, WS_EX_APPWINDOW);
    int cw = r.right - r.left, ch = r.bottom - r.top;
    int cx = (mi.rcWork.left + mi.rcWork.right - cw) / 2, cy = (mi.rcWork.top + mi.rcWork.bottom - ch) / 2;
    ++openCount;
    h = CreateWindowExW(WS_EX_APPWINDOW, L"AppWalletDialog", title.c_str(), st, cx, cy, cw, ch, nullptr, nullptr, g_inst, nullptr);
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)this);
    if (big) { RECT q; GetClientRect(h, &q); W = q.right / s; H = q.bottom / s; }
    BOOL dark = theme().dark;
    DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
    layout();
    if (text) {
        edit = CreateWindowExW(0, L"EDIT", text, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, h, (HMENU)1, g_inst, nullptr);
        SetWindowSubclass(edit, editProc, 1, (DWORD_PTR)this);
        SendMessageW(edit, EM_SETLIMITTEXT, 80, 0);
        if (cue) hint = cue;
        placeEdit();
        SendMessageW(edit, EM_SETSEL, 0, -1);
    }
    ShowWindow(h, SW_SHOW);
    SetForegroundWindow(h);
    SetFocus(edit ? edit : h);
}

// ---- picture of a wallet, on something that stands in for the desktop -----
static void previewWallet(const Wallet& w, const RectF& box, const std::wstring& name) {
    wchar_t wp[MAX_PATH] = L"";
    SystemParametersInfoW(SPI_GETDESKWALLPAPER, MAX_PATH, wp, 0);
    if (*wp) {
        gfx::fillRoundGradient(box, 12, 0x7D93A8, 0x4B6075);
        gfx::clip(box);
        for (int i = 0; i < 4; ++i) gfx::fillCircle(box.l + box.w() * (.12f + .27f * i), box.b + 8 - (i % 2) * 14, 46, 0x2F4358, .22f); // so transparency can be seen
        gfx::unclip();
    } else { // plain desktop colour
        COLORREF c = GetSysColor(COLOR_DESKTOP);
        uint32_t d = (uint32_t)GetRValue(c) << 16 | (uint32_t)GetGValue(c) << 8 | GetBValue(c);
        gfx::fillRound(box, 12, d);
        gfx::strokeRound(box, 12, 0x808080, .35f);
    }
    auto z = bodySize(w);
    float foot = w.showName ? 40.f : 0.f, k = std::min({1.f, (box.w() - 24) / z.w, (box.h() - 20 - foot) / z.h});
    Look l = w.look();
    l.outline *= k;
    RectF b = rectWH(box.cx() - z.w * k / 2, box.t + (box.h() - foot - z.h * k) / 2, z.w * k, z.h * k);
    drawWalletShape(l, b, 0, b, 0, false, nullptr);
    Theme t = themeOf(l);
    int n = (int)w.items.size();
    auto sl = previewSlots(w.look(), n ? n : 4, rectWH(0, 0, z.w, z.h)); // worked out at the real size, then made smaller
    for (auto& q : sl) q = rectWH(b.l + q.l * k, b.t + q.t * k, q.w() * k, q.h() * k);
    for (size_t i = 0; i < sl.size(); ++i) {
        if (n) gfx::image(w.items[i].id, sl[i]);
        else gfx::fillRound(sl[i], sl[i].w() * .26f, t.dark ? 0xFFFFFF : w.color, t.dark ? .16f : .17f);
    }
    if (w.showName) gfx::textHalo(name.empty() ? L"Name" : name, {std::max(box.l + 6, std::min(b.l - 6, b.cx() - 46)), b.b + 5, std::min(box.r - 6, std::max(b.r + 6, b.cx() + 46)), b.b + 38}, {12, 400, Align::Center, 2});
}
static bool sameSize(const Look& w, int x, int y) { return w.cellsX == x && w.cellsY == y; }

static void (*MainDlg_show)(const std::wstring& id) = nullptr; // shows a new wallet in the program window, when that is open
// ---- new wallet ----------------------------------------------------------
struct WalletDlg : Dlg {
    Wallet draft;
    void layout() override {
        hots.clear();
        field = {207, 48, W - 31, 68};
        for (int i = 0; i < (int)kColors.size(); ++i) hots.push_back({ID_COLOR + i, rectWH(196 + (i % 5) * 46.f, 120 + (i / 5) * 42.f, 32, 32), i == 0, true});
        for (int i = 0; i < 3; ++i) hots.push_back({ID_SIZE + i, rectWH(196 + i * 80.f, 238, 76, 32), i == 0, true});
        hots.push_back({ID_OK, rectWH(W - 20 - 112, H - 52, 112, 34), true, !trimmed(edit ? editText() : draft.name).empty()});
        hots.push_back({ID_CANCEL, rectWH(W - 20 - 112 - 98, H - 52, 88, 34), true, true});
    }
    void paint() override {
        Theme t = theme();
        previewWallet(draft, rectWH(20, 22, 152, 248), trimmed(edit ? editText() : draft.name));
        TextStyle lab{12.5f, 600, Align::Left, 1};
        gfx::text(L"Name", rectWH(196, 18, 200, 18), lab, t.text);
        drawField();
        gfx::text(L"Color", rectWH(196, 96, 200, 18), lab, t.text);
        for (int i = 0; i < (int)kColors.size(); ++i) {
            RectF r = find(ID_COLOR + i)->r;
            bool on = draft.color == kColors[i];
            gfx::fillCircle(r.cx(), r.cy(), hot == ID_COLOR + i && !on ? 15.f : on ? 12.f : 14.f, kColors[i]);
            if (on) gfx::strokeCircle(r.cx(), r.cy(), 15.5f, t.dark ? mix(kColors[i], 0xFFFFFF, .4f) : kColors[i], 1, 2);
            if (showFocus(ID_COLOR + i)) gfx::strokeRound(r.inset(-4), 20, t.text, .85f, 1.6f);
        }
        gfx::text(L"Size, in desktop icons", rectWH(196, 214, 200, 18), lab, t.text);
        segment(ID_SIZE, L"1 icon", sameSize(draft, 1, 1), draft.color);
        segment(ID_SIZE + 1, L"2 icons", sameSize(draft, 2, 1), draft.color);
        segment(ID_SIZE + 2, L"4 icons", sameSize(draft, 2, 2), draft.color);
        button(ID_CANCEL, L"Cancel", false, 0);
        button(ID_OK, L"Create wallet", true, draft.color);
    }
    void edited() override { layout(); }
    void command(int c) override {
        if (c >= ID_COLOR && c < ID_COLOR + (int)kColors.size()) { draft.color = kColors[c - ID_COLOR]; redraw(); }
        else if (c >= ID_SIZE && c < ID_SIZE + 3) { draft.cellsX = c == ID_SIZE ? 1 : 2; draft.cellsY = c == ID_SIZE + 2 ? 2 : 1; redraw(); }
        else if (c == ID_CANCEL) close();
        else if (c == ID_OK) {
            std::wstring n = trimmed(editText());
            if (n.empty()) { SetFocus(edit); return; }
            auto x = std::make_shared<Wallet>(draft);
            x->id = newId(); x->name = n; x->placed = false;
            g_wallets.push_back(x);
            close(); // deletes this
            rebuildTiles();
            saveStore();
            if (MainDlg_show) MainDlg_show(x->id);
            pickPrograms(x); // go straight on to filling it
        }
    }
    static WalletDlg* open;
    void done() override { open = nullptr; delete this; }
};
WalletDlg* WalletDlg::open = nullptr;
void newWallet() {
    if (WalletDlg::open) { SetForegroundWindow(WalletDlg::open->h); return; }
    refreshCell();
    auto d = new WalletDlg;
    WalletDlg::open = d;
    if (g_wallets.empty()) { d->draft.cellsX = d->draft.cellsY = 1; d->draft.name = L"Engineering Programs"; }
    else d->draft.look() = g_wallets.back()->look(); // same look as the others
    for (auto c : kColors) { // but a colour no other wallet uses yet
        bool used = false;
        for (auto& o : g_wallets) used |= o->color == c;
        if (!used) { d->draft.color = c; break; }
    }
    d->create(L"New wallet", 452, 340, nullptr, d->draft.name.c_str(), L"For example, Design Tools");
}

// ---- the program's own window --------------------------------------------
// Left: every wallet. Right: its programs, its look, or the settings. Changes show on the desktop at once.
enum { ID_NEW = 30, ID_SETTINGS, ID_TAB, ID_MORE = 36, ID_ADDP, ID_ADDF, ID_ADDFILE, ID_SORT, ID_ALL, ID_RENAME, ID_MOVE, ID_REMOVE, ID_PUTBACK,
       ID_SET = 400, ID_THEME = 420, ID_DROPS = 424, ID_KEYS = 428, ID_LINEUP = 440, ID_BACKUP, ID_RESTORE, ID_GITHUB, ID_QUIT, ID_CLICK = 230, ID_ITEM = 20000 };
struct MainDlg : Dlg {
    static constexpr int S_W = 0, S_H = 1, S_CLEAR = 2, S_OUT = 3, S_CORNER = 4, S_OPEN = 5;
    static constexpr float LW = 212, TOP = 64, RH = 34, CW = 100, CH = 100, ICON = 44;
    float X0 = LW + 24, X1 = LW + 24 + 118;
    Page page = Page::Programs;
    std::wstring sel;        // wallet shown on the right
    bool all = false;        // look of all wallets
    struct Was { std::wstring id; Wallet w; }; // look, name and place
    std::vector<Was> before; // for "Undo changes"
    bool filling = false, toAll = false, changed = false;
    float side = 0, scroll = 0;
    std::set<std::wstring> pick; // selected programs
    int anchor = -1, press = -1, over = -1;   // over: wallet on the left while programs are dragged onto it
    bool lifting = false; int put = -1;       // put: place where the lifted programs would go
    float lx = 0, ly = 0, px = 0, py = 0;
    Com<IDropTarget> drop; bool dropHot = false;
    static MainDlg* open;

    WalletPtr one() const { return all ? nullptr : findWallet(sel); }
    const Wallet& shown() const { auto w = one(); return w ? *w : *g_wallets.front(); }
    float right() const { return std::min(W - 24, X0 + 620); }
    RectF row(int i) const { return rectWH(X0, H - 66 - (12 - i) * RH, right() - X0, RH); }
    RectF grid() const { return {X0 - 8, TOP + 54, W - 12, H - 52}; }
    int cols() const { return std::max(1, (int)((grid().w() - 14) / CW)); }
    float maxScroll() const { auto w = one(); int n = w ? (int)w->items.size() : 0; return std::max(0.f, ((n + cols() - 1) / cols()) * CH + 8 - grid().h()); }
    RectF cell(int i) const { RectF g = grid(); return rectWH(g.l + 4 + (i % cols()) * CW, g.t + 4 + (i / cols()) * CH - scroll, CW, CH); }

    template <class F> void each(F f) {
        toAll = false; changed = true;
        if (auto w = one()) f(*w); else for (auto& w : g_wallets) f(*w);
        layoutTiles(sel, !sliding); // places are kept once the slider is let go
        if (!sliding) saveStore();
        redraw();
    }
    void released() override { layoutTiles(sel, true); saveStore(); redraw(); }
    void remember() { changed = false; before.clear(); for (auto& w : g_wallets) { before.push_back({w->id, *w}); before.back().w.items.clear(); } }

    void layout() override {
        hots.clear(); sliders.clear();
        // left side
        hots.push_back({ID_NEW, rectWH(14, 14, LW - 28, 34), true, true});
        float listT = 60, listB = H - 52, y0 = listT - side;
        int n = (int)g_wallets.size();
        side = clampf(side, 0, std::max(0.f, (n + 1) * 36.f + 12 - (listB - listT)));
        if (n) for (int i = 0; i <= n; ++i) {
            RectF r = rectWH(12, y0 + i * 36.f + (i ? 6 : 0), LW - 24, 34);
            if (r.b > listT && r.t < listB) hots.push_back({ID_SIDE + i, {r.l, std::max(r.t, listT), r.r, std::min(r.b, listB)}, i == 0, true});
        }
        hots.push_back({ID_SETTINGS, rectWH(12, H - 44, LW - 24, 34), true, true});
        if (page == Page::Settings) layoutSettings();
        else if (n) {
            if (one()) {
                hots.push_back({ID_TAB, rectWH(W - 24 - 40 - 188, 16, 92, 30), true, true});
                hots.push_back({ID_TAB + 1, rectWH(W - 24 - 40 - 94, 16, 92, 30), true, true});
                hots.push_back({ID_MORE, rectWH(W - 24 - 32, 16, 32, 30), true, true});
            }
            if (page == Page::Look) layoutLook(); else layoutPrograms();
        }
        if (edit) { bool on = page == Page::Look && one(); if (on != (bool)IsWindowVisible(edit)) { if (!on && GetFocus() == edit) SetFocus(h); ShowWindow(edit, on ? SW_SHOW : SW_HIDE); } if (on) placeEdit(); }
    }
    // ---- programs ----
    void layoutPrograms() {
        auto w = one();
        if (!w) return;
        scroll = clampf(scroll, 0, maxScroll());
        float x = X0, y = TOP;
        auto btn = [&](int id, const wchar_t* t, bool on = true, float extra = 26) { float bw = gfx::textWidth(t, {13, 400}) + extra; hots.push_back({id, rectWH(x, y, bw, 34), true, on}); x += bw + 8; };
        btn(ID_ADDP, L"Add programs", true, 34); btn(ID_ADDF, L"Add folders"); btn(ID_ADDFILE, L"Add a file");
        if (pick.empty()) { if (w->items.size() > 1) { btn(ID_SORT, L"Sort"); btn(ID_ALL, L"Start all"); } }
        else { btn(ID_RENAME, L"Rename", pick.size() == 1); if (g_wallets.size() > 1) btn(ID_MOVE, L"Move to"); btn(ID_REMOVE, L"Remove"); }
        if (canUndoRemove(sel)) hots.push_back({ID_PUTBACK, rectWH(W - 24 - 70, H - 42, 70, 30), true, true});
    }
    void sign(int id, Glyph g, const wchar_t* label, bool primary = false, uint32_t col = 0) {
        auto q = find(id);
        if (!q) return;
        button(id, label, primary, col);
        (void)g;
    }
    void paintPrograms() {
        Theme t = theme();
        auto w = one();
        if (!w) return;
        uint32_t col = w->color, ac = t.dark ? mix(col, 0xFFFFFF, .3f) : col;
        size_t n = w->items.size();
        sign(ID_ADDP, Glyph::Programs, L"Add programs", true, col);
        sign(ID_ADDF, Glyph::Folder, L"Add folders"); sign(ID_ADDFILE, Glyph::File, L"Add a file");
        sign(ID_SORT, Glyph::Sort, L"Sort"); sign(ID_ALL, Glyph::OpenAll, L"Start all");
        sign(ID_RENAME, Glyph::Rename, L"Rename"); sign(ID_MOVE, Glyph::Folder, L"Move to"); sign(ID_REMOVE, Glyph::Remove, L"Remove");
        RectF g = grid();
        if (dropHot) gfx::strokeRound(g.inset(2), 10, ac, 1, 2);
        if (!n) {
            gfx::text(L"This wallet is empty", rectWH(X0, g.t + g.h() * .32f, W - X0 - 24, 24), {16, 600, Align::Center, 1}, t.text);
            gfx::text(L"Add programs or folders with the buttons above, or drag them here from the desktop or File Explorer.", rectWH(X0 + 60, g.t + g.h() * .32f + 28, W - X0 - 144, 40), {13, 400, Align::Center, 2}, t.dim);
        }
        gfx::clip(g);
        for (int i = 0; i < (int)n; ++i) {
            RectF c = cell(i);
            if (c.b < g.t || c.t > g.b) continue;
            const Item& it = w->items[i];
            bool on = pick.count(it.id);
            RectF q = c.inset(3);
            if (on) { gfx::fillRound(q, 8, ac, t.dark ? .26f : .15f); gfx::strokeRound(q, 8, ac, .8f, 1.2f); }
            else if (hot == ID_ITEM + i) gfx::fillRound(q, 8, t.dark ? 0xFFFFFF : 0x000000, .055f);
            float a = lifting && on ? .35f : 1;
            RectF ic = rectWH(c.cx() - ICON / 2, c.t + 11, ICON, ICON);
            icon(it, ic, col, a);
            gfx::text(it.name, {c.l + 6, ic.b + 6, c.r - 6, c.b}, {12, 400, Align::Center, 2}, t.text, a);
            if (lifting && put == i) gfx::fillRound({c.l - 1.5f, c.t + 8, c.l + 1.5f, c.b - 8}, 1.5f, ac);
            if (lifting && put == (int)n && i == (int)n - 1) gfx::fillRound({c.r - 1.5f, c.t + 8, c.r + 1.5f, c.b - 8}, 1.5f, ac);
        }
        gfx::unclip();
        if (maxScroll() > 0) { float k = g.h() * g.h() / (g.h() + maxScroll()); gfx::fillRound(rectWH(W - 9, g.t + (g.h() - k) * scroll / maxScroll(), 4, k), 2, t.dark ? 0xFFFFFF : 0x000000, .26f); }
        gfx::line(LW, H - 52, W, H - 52, t.plateLine, 1, 1);
        std::wstring name, msg = !pick.empty() ? std::to_wstring(pick.size()) + L" selected. Drag to rearrange, or onto another wallet on the left." : n ? L"Double-click starts a program. Click to select, then rename, move or remove." : L"";
        if (canUndoRemove(sel, &name)) msg = L"\x201C" + name + L"\x201D removed";
        gfx::text(msg, {X0, H - 52, W - 110, H}, {12.5f, 400, Align::Left, 1}, t.dim, 1, true);
        button(ID_PUTBACK, L"Undo", false, 0);
        if (lifting) { // what is being dragged, under the mouse
            float ox = lx + 8, oy = ly + 6; int k = 0;
            for (auto& it : w->items) if (pick.count(it.id) && k < 3) { icon(it, rectWH(ox + k * 7, oy + k * 7, 32, 32), col, .92f); ++k; }
            if (pick.size() > 1) { gfx::fillCircle(ox + 34 + k * 7, oy, 10, ac); gfx::text(std::to_wstring(pick.size()), rectWH(ox + 24 + k * 7, oy - 10, 20, 20), {11, 600, Align::Center, 1}, onColor(ac), 1, true); }
        }
    }
    static void icon(const Item& it, const RectF& r, uint32_t col, float a) {
        auto img = iconGet(it.id);
        if (img && img->w) gfx::image(it.id, r, a);
        else if (img) { gfx::fillRound(r, r.w() * .22f, col, a); gfx::text(it.name.substr(0, 1), r, {r.w() * .46f, 600, Align::Center, 1}, onColor(col), a, true); }
        else gfx::fillRound(r, r.w() * .22f, 0x808080, .12f * a);
    }
    int itemAt(float x, float y) const {
        auto w = one();
        if (page != Page::Programs || !w || !grid().has(x, y)) return -1;
        for (int i = 0; i < (int)w->items.size(); ++i) if (cell(i).inset(2).has(x, y)) return i;
        return -1;
    }
    int walletAt(float x, float y) const { for (auto& q : hots) if (q.id > ID_SIDE && q.id < ID_SIDE + 1 + (int)g_wallets.size() && q.r.has(x, y)) return q.id - ID_SIDE - 1; return -1; }
    bool grab(float x, float y) override {
        auto w = one();
        if (page != Page::Programs || !w || !grid().has(x, y)) return false;
        int i = itemAt(x, y);
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        SetFocus(h);
        press = i; px = x; py = y;
        if (i < 0) { pick.clear(); redraw(); return true; }
        auto id = w->items[i].id;
        if (dbl && !ctrl && !shift) { press = -1; startItem(sel, id); return true; }
        if (shift && anchor >= 0) { pick.clear(); for (int k = std::min(anchor, i); k <= std::max(anchor, i) && k < (int)w->items.size(); ++k) pick.insert(w->items[k].id); }
        else if (ctrl) { if (!pick.erase(id)) pick.insert(id); anchor = i; }
        else { if (!pick.count(id)) pick = {id}; anchor = i; }
        redraw();
        return true;
    }
    void drag(float x, float y) override {
        auto w = one();
        if (!w || press < 0 || pick.empty()) return;
        if (!lifting && fabsf(x - px) + fabsf(y - py) < 7) return;
        lifting = true; lx = x; ly = y;
        over = walletAt(x, y);
        put = -1;
        RectF g = grid();
        if (over < 0 && g.has(x, y)) {
            int c = (int)clampf((x - g.l - 4) / CW + .5f, 0, (float)cols()), r = (int)std::max(0.f, (y - g.t - 4 + scroll) / CH);
            put = std::min((int)w->items.size(), r * cols() + c);
            if (y < g.t + 20) scroll = std::max(0.f, scroll - 14);
            if (y > g.b - 20) scroll = std::min(maxScroll(), scroll + 14);
        }
        redraw();
    }
    void dropped(float x, float y) override {
        auto w = one();
        bool l = lifting; int o = over, p = put, was = press;
        lifting = false; over = put = press = -1;
        if (!w) return;
        if (!l) { // a plain click on one of several selected ones selects just that one
            if (was >= 0 && was < (int)w->items.size() && GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0 && itemAt(x, y) == was) pick = {w->items[was].id};
        } else if (o >= 0 && g_wallets[o] != w) {
            std::vector<std::wstring> ids;
            for (auto& i : w->items) if (pick.count(i.id)) ids.push_back(i.id);
            pick.clear();
            moveItems(w, g_wallets[o], ids);
        } else if (p >= 0) {
            std::vector<Item> a, b, c;
            for (int i = 0; i < (int)w->items.size(); ++i) { auto& it = w->items[i]; (pick.count(it.id) ? b : i < p ? a : c).push_back(it); }
            a.insert(a.end(), b.begin(), b.end()); a.insert(a.end(), c.begin(), c.end());
            w->items = a;
            saveStore();
            refreshWallet(sel);
        }
        redraw();
    }
    // ---- look ----
    void layoutLook() {
        const Wallet& w = shown();
        field = {X1 + 11, row(0).t + 7, right() - 11, row(0).t + 27};
        float y = row(1).t, x = X1;
        for (int i = 0; i <= (int)kColors.size(); ++i) hots.push_back({ID_COLOR + i, rectWH(X1 + i * 28.6f, y + 4, 26, 26), i == 0, true});
        static const float sw[] = {58, 62, 58, 62, 64};
        for (int i = 0; i < 5; ++i) { hots.push_back({ID_SIZE + i, rectWH(x, row(2).t + 2, sw[i], 30), i == 0, true}); x += sw[i] + 4; }
        auto z = bodySize(w);
        auto pxs = [](float v) { return std::to_wstring(std::lround(v)) + L" px"; };
        auto pc = [](float v) { return std::to_wstring(std::lround(v * 100)) + L" %"; };
        float sr = right() - 64;
        auto sl = [&](int k, int r, float lo, float hi, float v, const std::wstring& t) { sliders.push_back({ID_SLIDER + k, {X1 - 4, row(r).t + 5, sr, row(r).b - 5}, lo, hi, v, t}); };
        sl(S_W, 3, 40, std::max(640.f, z.w), z.w, pxs(z.w)); sl(S_H, 4, 40, std::max(640.f, z.h), z.h, pxs(z.h));
        sl(S_CLEAR, 5, 0, 1, w.clear, w.clear < .005f ? L"Off" : pc(w.clear));
        sl(S_OUT, 6, 0, 20, w.outline, w.outline < .3f ? L"None" : pxs(w.outline));
        sl(S_CORNER, 7, 0, 1, w.corner, pc(w.corner));
        for (int i = 0; i < 3; ++i) hots.push_back({ID_BACK + i, rectWH(X1 + i * 98.f, row(8).t + 2, 94, 30), i == 0, true});
        for (int i = 0; i < 3; ++i) hots.push_back({ID_CLICK + i, rectWH(X1 + i * 108.f, row(9).t + 2, 104, 30), i == 0, true});
        sl(S_OPEN, 10, 32, 96, w.openIcon, pxs(w.openIcon));
        for (auto& q : sliders) hots.push_back({q.id, q.r, true, true});
        hots.push_back({ID_SHOWNAME, rectWH(X1 - 3, row(11).t + 4, 118, 26), true, true});
        hots.push_back({ID_CLEAROUT, rectWH(X1 + 122, row(11).t + 4, 180, 26), true, w.clear > 0});
        if (one() && g_wallets.size() > 1) hots.push_back({ID_TOALL, rectWH(X0, H - 43, 186, 34), true, true});
        hots.push_back({ID_UNDO, rectWH(right() - 122, H - 43, 122, 34), true, changed});
    }
    void paintLook() {
        Theme t = theme();
        const Wallet& w = shown();
        uint32_t col = w.color, ac = t.dark ? mix(col, 0xFFFFFF, .25f) : col;
        previewWallet(w, {X0, TOP - 6, right(), row(0).t - 8}, w.name);
        auto label = [&](int i, const wchar_t* s) { RectF r = row(i); gfx::text(s, {r.l, r.t, X1 - 8, r.b}, {13, 400, Align::Left, 1}, t.text, 1, true); };
        if (one()) { label(0, L"Name"); drawField(); }
        else gfx::text(L"What you change here changes on every wallet. The rest stays as it is.", row(0), {12.5f, 400, Align::Left, 1}, t.dim, 1, true);
        label(1, L"Color");
        bool own = true;
        for (auto c : kColors) own &= c != w.color;
        for (int i = 0; i <= (int)kColors.size(); ++i) {
            RectF r = find(ID_COLOR + i)->r;
            bool last = i == (int)kColors.size(), on = last ? own : w.color == kColors[i];
            uint32_t c = last ? own ? w.color : t.field : kColors[i];
            gfx::fillCircle(r.cx(), r.cy(), on ? 9.f : hot == ID_COLOR + i ? 12.f : 11.f, c);
            if (last && !own) { gfx::strokeCircle(r.cx(), r.cy(), 11, t.dim, 1, 1.2f); drawGlyph(Glyph::Plus, r.cx(), r.cy(), t.text, 1); }
            if (on) gfx::strokeCircle(r.cx(), r.cy(), 12, t.dark ? mix(c, 0xFFFFFF, .4f) : c, 1, 1.8f);
            if (showFocus(ID_COLOR + i)) gfx::strokeRound(r.inset(-1.5f), 15, t.text, .85f, 1.6f);
        }
        label(2, L"Size");
        segment(ID_SIZE, L"1 icon", sameSize(w, 1, 1), col);
        segment(ID_SIZE + 1, L"2 wide", sameSize(w, 2, 1), col);
        segment(ID_SIZE + 2, L"2 tall", sameSize(w, 1, 2), col);
        segment(ID_SIZE + 3, L"4 icons", sameSize(w, 2, 2), col);
        segment(ID_SIZE + 4, L"My size", !w.cellsX, col);
        label(3, L"Width"); label(4, L"Height"); label(5, L"Transparency"); label(6, L"Outline"); label(7, L"Round corners"); label(8, L"Background");
        label(9, L"Click an icon"); label(10, L"Icons when open");
        for (auto& q : sliders) slider(q, ac);
        segment(ID_BACK, L"Automatic", w.back == 0, col); segment(ID_BACK + 1, L"Light", w.back == 1, col); segment(ID_BACK + 2, L"Dark", w.back == 2, col);
        segment(ID_CLICK, L"Automatic", w.click == 0, col); segment(ID_CLICK + 1, L"Starts it", w.click == 1, col); segment(ID_CLICK + 2, L"Opens wallet", w.click == 2, col);
        tick(ID_SHOWNAME, L"Show name", w.showName, ac);
        if (w.clear > 0) tick(ID_CLEAROUT, L"Transparent outline", w.clearOutline, ac);
        gfx::line(LW, H - 52, W, H - 52, t.plateLine, 1, 1);
        button(ID_TOALL, toAll ? L"All wallets match now" : L"Use this look for all", false, 0);
        if (changed) button(ID_UNDO, L"Undo changes", false, 0);
    }
    // ---- settings ----
    float setY(int i) const { return TOP + i * 38.f; }
    void layoutSettings() {
        float w = right() - X0;
        for (int i = 0; i < 5; ++i) hots.push_back({ID_SET + i, rectWH(X0 - 3, setY(i), w, 30), true, true});
        for (int i = 0; i < 3; ++i) {
            hots.push_back({ID_THEME + i, rectWH(X0 + 210 + i * 130.f, setY(5) + 6, 126, 30), i == 0, true});
            hots.push_back({ID_DROPS + i, rectWH(X0 + 210 + i * 130.f, setY(6) + 6, 126, 30), i == 0, true});
            hots.push_back({ID_KEYS + i, rectWH(X0 + 210 + i * 130.f, setY(7) + 6, 126, 30), i == 0, true});
        }
        float x = X0, y = setY(9);
        for (auto [id, bw] : {std::pair<int, float>{ID_LINEUP, 210}, {ID_BACKUP, 110}, {ID_RESTORE, 110}}) { hots.push_back({id, rectWH(x, y, bw, 34), true, id == ID_RESTORE || !g_wallets.empty()}); x += bw + 10; }
        hots.push_back({ID_GITHUB, rectWH(X0 - 3, H - 43, 250, 34), true, true});
        hots.push_back({ID_QUIT, rectWH(right() - 140, H - 43, 140, 34), true, true});
    }
    void paintSettings() {
        Theme t = theme();
        uint32_t c = kColors[0], ac = t.dark ? mix(c, 0xFFFFFF, .25f) : c;
        gfx::text(L"Settings", rectWH(X0, 16, 300, 30), {20, 600, Align::Left, 1}, t.text, 1, true);
        tick(ID_SET, L"Start with Windows", shellx::startsWithWindows(), ac);
        tick(ID_SET + 1, L"Line up with desktop icons and other wallets when moving or resizing (hold Ctrl to move freely)", g_settings.snap, ac);
        tick(ID_SET + 2, L"Lock wallet positions and sizes", g_settings.locked, ac);
        tick(ID_SET + 3, L"Show the ribbon in open wallets", g_settings.ribbon, ac);
        tick(ID_SET + 4, L"Close the wallet after starting a program", g_settings.closeAfter, ac);
        auto label = [&](int i, const wchar_t* s) { gfx::text(s, rectWH(X0, setY(i) + 6, 204, 30), {13, 400, Align::Left, 1}, t.text, 1, true); };
        label(5, L"Light or dark"); label(6, L"After adding a desktop icon"); label(7, L"Keys for quick search");
        segment(ID_THEME, L"Same as Windows", g_settings.theme == 0, c); segment(ID_THEME + 1, L"Light", g_settings.theme == 1, c); segment(ID_THEME + 2, L"Dark", g_settings.theme == 2, c);
        segment(ID_DROPS, L"Ask me", g_settings.desktopIcons == 0, c); segment(ID_DROPS + 1, L"Take it off", g_settings.desktopIcons == 1, c); segment(ID_DROPS + 2, L"Keep it there", g_settings.desktopIcons == 2, c);
        segment(ID_KEYS, L"Off", g_settings.hotkey == 0, c); segment(ID_KEYS + 1, L"Ctrl+Alt+Space", g_settings.hotkey == 1, c); segment(ID_KEYS + 2, L"Ctrl+Alt+W", g_settings.hotkey == 2, c);
        gfx::text(!hotkeyWorks() ? L"Another program already uses these keys. Choose the other ones." : L"Quick search finds and starts any program from anywhere, without going to the desktop.",
            rectWH(X0, setY(8) + 4, right() - X0, 20), {12, 400, Align::Left, 1}, hotkeyWorks() ? t.dim : t.dark ? 0xFF9AA4 : 0xB33745);
        button(ID_LINEUP, L"Line up wallets on the right", false, 0); button(ID_BACKUP, L"Back up\x2026", false, 0); button(ID_RESTORE, L"Restore\x2026", false, 0);
        gfx::line(LW, H - 52, W, H - 52, t.plateLine, 1, 1);
        gfx::text(APP_NAME L" " APP_VERSION L"  \x00B7  Open its GitHub page", rectWH(X0, H - 43, 260, 34), {12.5f, 400, Align::Left, 1}, hot == ID_GITHUB ? t.text : t.dim, 1, true);
        button(ID_QUIT, L"Quit " APP_NAME, false, 0);
    }

    void paint() override {
        Theme t = theme();
        gfx::fillRound({0, 0, LW, H}, 0, mix(t.window, t.dark ? 0xFFFFFF : 0x000000, .035f));
        gfx::line(LW, 0, LW, H, t.plateLine, 1, 1);
        button(ID_NEW, L"New wallet", true, kColors[0]);
        gfx::clip({0, 60, LW, H - 52});
        auto bg = [&](const Hot* q, bool on, uint32_t ac) {
            if (on) gfx::fillRound(q->r, 7, ac, t.dark ? .28f : .16f);
            else if (hot == q->id) gfx::fillRound(q->r, 7, t.dark ? 0xFFFFFF : 0x000000, .055f);
            if (showFocus(q->id)) gfx::strokeRound(q->r, 7, t.text, .85f, 1.6f);
        };
        for (int i = 0; i <= (int)g_wallets.size(); ++i) {
            auto q = find(ID_SIDE + i);
            if (!q) continue;
            RectF r = rectWH(12, 60 - side + i * 36.f + (i ? 6 : 0), LW - 24, 34);
            bool on = page != Page::Settings && (i == 0 ? all : !all && g_wallets[i - 1]->id == sel);
            uint32_t c = i ? g_wallets[i - 1]->color : kColors[0];
            bg(q, on, t.dark ? mix(c, 0xFFFFFF, .25f) : c);
            if (lifting && over == i - 1 && i) gfx::strokeRound(r, 7, t.dark ? mix(c, 0xFFFFFF, .4f) : c, 1, 2);
            if (i == 0) for (int k = 0; k < 4; ++k) gfx::fillRound(rectWH(r.l + 10 + (k % 2) * 8.f, r.cy() - 7.5f + (k / 2) * 8.f, 6.5f, 6.5f), 2, g_wallets[k % g_wallets.size()]->color);
            else gfx::fillRound(rectWH(r.l + 10, r.cy() - 7.5f, 14.5f, 14.5f), 4, c);
            std::wstring cnt = i ? std::to_wstring(g_wallets[i - 1]->items.size()) : L"";
            gfx::text(i == 0 ? L"Look of all wallets" : g_wallets[i - 1]->name, {r.l + 34, r.t, r.r - (i ? 36 : 6), r.b}, {13, on ? 600 : 400, Align::Left, 1}, t.text, 1, true);
            if (i) gfx::text(cnt, {r.r - 34, r.t, r.r - 6, r.b}, {12, 400, Align::Center, 1}, t.dim, 1, true);
        }
        gfx::unclip();
        if (auto q = find(ID_SETTINGS)) {
            bg(q, page == Page::Settings, t.dark ? 0x7FA5F0 : kColors[0]);
            drawGlyph(Glyph::Gear, q->r.l + 17, q->r.cy(), t.text, .85f);
            gfx::text(L"Settings", {q->r.l + 34, q->r.t, q->r.r, q->r.b}, {13, page == Page::Settings ? 600 : 400, Align::Left, 1}, t.text, 1, true);
        }
        if (page == Page::Settings) { paintSettings(); return; }
        if (g_wallets.empty()) {
            gfx::text(L"Make your first wallet", rectWH(LW, H * .38f, W - LW, 28), {20, 600, Align::Center, 1}, t.text);
            gfx::text(L"A wallet sits on your desktop and keeps programs and folders together under one name.", rectWH(LW + 80, H * .38f + 36, W - LW - 160, 44), {13.5f, 400, Align::Center, 2}, t.dim);
            return;
        }
        auto w = one();
        float tr = (w ? W - 24 - 40 - 188 : W - 24) - 12;
        gfx::text(w ? w->name : L"Look of all wallets", {X0, 14, tr, 48}, {20, 600, Align::Left, 1}, t.text, 1, true);
        if (w) {
            segment(ID_TAB, L"Programs", page == Page::Programs, w->color);
            segment(ID_TAB + 1, L"Look", page == Page::Look, w->color);
            auto q = find(ID_MORE);
            gfx::fillRound(q->r, 7, hot == ID_MORE ? t.rowHot : t.row);
            gfx::strokeRound(q->r, 7, t.fieldLine, .9f, 1);
            drawGlyph(Glyph::More, q->r.cx(), q->r.cy(), t.text, 1);
            if (showFocus(ID_MORE)) gfx::strokeRound(q->r.inset(-3), 9, t.text, .85f, 1.6f);
        }
        if (page == Page::Look) paintLook(); else paintPrograms();
    }
    void go(Page p, const std::wstring& id, bool every = false) {
        page = p; all = every && p == Page::Look; toAll = false; pick.clear(); anchor = -1; scroll = 0;
        if (!id.empty()) sel = id;
        if (!findWallet(sel)) sel = g_wallets.empty() ? L"" : g_wallets.front()->id;
        if (p == Page::Look) { refreshCell(); layoutTiles(L"", true); remember(); }
        filling = true;
        if (auto w = one()) { SetWindowTextW(edit, w->name.c_str()); requestIcons(*w); }
        filling = false;
        focus = p == Page::Look && one() ? 0 : -1;
        redraw();
    }
    void edited() override {
        if (filling) return;
        auto w = one();
        auto n = trimmed(editText());
        if (!w || n.empty() || n == w->name) return;
        w->name = n;
        changed = true;
        refreshWallet(sel);
        saveStore();
        layout();
    }
    void slid(int id, float v) override {
        int k = id - ID_SLIDER;
        if (k == S_W || k == S_H) {
            v = std::round(v);
            for (int n = 1; n <= 8; ++n) { auto c = k == S_W ? cellSize(n, 1).w : cellSize(1, n).h; if (fabsf(c - v) < 4) v = c; } // catches on whole icons
            each([&](Wallet& w) { auto z = bodySize(w); w.w = k == S_W ? v : z.w; w.h = k == S_H ? v : z.h; w.cellsX = w.cellsY = 0; });
        } else if (k == S_CLEAR) each([&](Wallet& w) { w.clear = std::round(v * 20) / 20; });
        else if (k == S_OUT) each([&](Wallet& w) { w.outline = std::round(v * 2) / 2; });
        else if (k == S_CORNER) each([&](Wallet& w) { w.corner = std::round(v * 50) / 50; });
        else if (k == S_OPEN) each([&](Wallet& w) { w.openIcon = std::round(v / 4) * 4; });
    }
    bool arrow(int d) override {
        for (auto& q : sliders) if (q.id == focus) {
            int k = q.id - ID_SLIDER;
            float step = k == S_W || k == S_H ? 5 : k == S_OUT ? .5f : k == S_OPEN ? 4 : .05f;
            slid(q.id, clampf(q.val + d * step, q.lo, q.hi));
            return true;
        }
        return false;
    }
    void wheel(float n) override {
        POINT c; GetCursorPos(&c); ScreenToClient(h, &c);
        if (c.x / s < LW) side -= n * 36; else if (page == Page::Programs) scroll = clampf(scroll - n * CH * .8f, 0, maxScroll());
        redraw();
    }
    void context(float x, float y) override {
        POINT c; GetCursorPos(&c);
        int i = itemAt(x, y), k = walletAt(x, y);
        auto w = one();
        if (i >= 0 && w) { auto id = w->items[i].id; if (!pick.count(id)) pick = {id}; redraw(); showItemMenu(w, id, c, h); }
        else if (k >= 0) { go(page == Page::Settings ? Page::Programs : page, g_wallets[k]->id); showWalletMenu(g_wallets[k], c, h); }
    }
    bool key(WPARAM k) override {
        auto w = one();
        if (page != Page::Programs || !w) return false;
        if (k == VK_DELETE && !pick.empty()) { command(ID_REMOVE); return true; }
        if (k == VK_F2 && pick.size() == 1) { command(ID_RENAME); return true; }
        if (k == 'A' && GetKeyState(VK_CONTROL) < 0) { for (auto& i : w->items) pick.insert(i.id); redraw(); return true; }
        if (k == 'Z' && GetKeyState(VK_CONTROL) < 0 && canUndoRemove(sel)) { undoRemove(sel); return true; }
        return false;
    }
    POINT under(int id) { POINT p{}; if (auto q = find(id)) { p = {(LONG)(q->r.l * s), (LONG)((q->r.b + 4) * s)}; ClientToScreen(h, &p); } return p; }
    void command(int c) override {
        if (c == ID_CANCEL) { close(); return; } // closing keeps the changes
        if (c == ID_NEW) { newWallet(); return; }
        if (c == ID_SETTINGS) { go(Page::Settings, L""); return; }
        if (c >= ID_SIDE && c <= ID_SIDE + (int)g_wallets.size()) {
            int i = c - ID_SIDE - 1;
            if (i < 0) go(Page::Look, L"", true); else go(page == Page::Look && !all ? Page::Look : Page::Programs, g_wallets[i]->id);
            return;
        }
        auto w = one();
        if (c == ID_TAB || c == ID_TAB + 1) { go(c == ID_TAB ? Page::Programs : Page::Look, sel); return; }
        if (page == Page::Settings) {
            if (c == ID_SET) shellx::setStartWithWindows(!shellx::startsWithWindows());
            else if (c == ID_SET + 1) g_settings.snap = !g_settings.snap;
            else if (c == ID_SET + 2) g_settings.locked = !g_settings.locked;
            else if (c == ID_SET + 3) g_settings.ribbon = !g_settings.ribbon;
            else if (c == ID_SET + 4) g_settings.closeAfter = !g_settings.closeAfter;
            else if (c >= ID_THEME && c < ID_THEME + 3) { g_settings.theme = c - ID_THEME; BOOL d = theme().dark; DwmSetWindowAttribute(h, 20, &d, sizeof d); }
            else if (c >= ID_DROPS && c < ID_DROPS + 3) g_settings.desktopIcons = c - ID_DROPS;
            else if (c >= ID_KEYS && c < ID_KEYS + 3) g_settings.hotkey = c - ID_KEYS;
            else if (c == ID_LINEUP) {
                if (askChoice(L"Line up all wallets?", L"They move into neat columns at the right side of the main screen, clear of your desktop icons.", {L"Line up", L"Cancel"}, 1, L"", nullptr) == 0) { lineUpTiles(); saveStore(); }
            } else if (c == ID_BACKUP) {
                auto f = shellx::browseSave(h, L"My wallets");
                if (!f.empty() && !backupTo(f)) askChoice(L"The backup could not be saved", L"Choose another folder and try again.", {L"OK"}, 0, L"", nullptr);
            } else if (c == ID_RESTORE) {
                auto f = shellx::browseOpen(h);
                if (f.empty()) return;
                int r = g_wallets.empty() ? 0 : askChoice(L"Replace your wallets, or add to them?", L"The wallets you have now can stay, with the ones from the backup next to them.", {L"Add to mine", L"Replace mine", L"Cancel"}, 2, L"", nullptr);
                if (r == 2) return;
                if (!restoreFrom(f, r == 1)) askChoice(L"This file is not an App Wallet backup", L"Nothing was changed.", {L"OK"}, 0, L"", nullptr);
                for (auto& x : g_wallets) requestIcons(*x);
                rebuildTiles();
            } else if (c == ID_GITHUB) { ShellExecuteW(nullptr, L"open", L"https://github.com/rady-radwan/app_wallet", nullptr, nullptr, SW_SHOWNORMAL); return; }
            else if (c == ID_QUIT) { PostMessageW(g_main, WM_CLOSE, 0, 0); return; }
            else return;
            applySettings();
            layoutTiles();
            redraw();
            return;
        }
        if (g_wallets.empty()) return;
        if (c == ID_MORE && w) { showWalletMenu(w, under(ID_MORE), h); return; }
        if (page == Page::Programs) {
            if (!w) return;
            if (c == ID_ADDP) pickPrograms(w);
            else if (c == ID_ADDF) pickPrograms(w, true);
            else if (c == ID_ADDFILE) addFiles(w, false, h);
            else if (c == ID_SORT) showSortMenu(w, under(ID_SORT), h);
            else if (c == ID_ALL) startAll(w);
            else if (c == ID_RENAME && pick.size() == 1) renameItem(w, *pick.begin());
            else if (c == ID_PUTBACK) undoRemove(sel);
            else if (c == ID_REMOVE) { auto v = pick; pick.clear(); for (auto& id : v) removeItem(w, id); }
            else if (c == ID_MOVE) {
                HMENU m = CreatePopupMenu();
                std::vector<WalletPtr> to;
                for (auto& o : g_wallets) if (o != w) { to.push_back(o); std::wstring n = o->name; for (size_t i = 0; (i = n.find(L'&', i)) != std::wstring::npos; i += 2) n.insert(i, 1, L'&'); AppendMenuW(m, MF_STRING, to.size(), n.c_str()); }
                POINT p = under(ID_MOVE);
                int r = TrackPopupMenu(m, TPM_RETURNCMD, p.x, p.y, 0, h, nullptr);
                DestroyMenu(m);
                if (r > 0) { std::vector<std::wstring> ids; for (auto& i : w->items) if (pick.count(i.id)) ids.push_back(i.id); pick.clear(); moveItems(w, to[r - 1], ids); }
            }
            return;
        }
        if (c >= ID_COLOR && c < ID_COLOR + (int)kColors.size()) each([&](Wallet& w) { w.color = kColors[c - ID_COLOR]; });
        else if (c == ID_COLOR + (int)kColors.size()) {
            static COLORREF mine[16] = {};
            uint32_t v = shown().color;
            CHOOSECOLORW cc{};
            cc.lStructSize = sizeof cc; cc.hwndOwner = h; cc.lpCustColors = mine; cc.Flags = CC_FULLOPEN | CC_RGBINIT;
            cc.rgbResult = RGB(v >> 16 & 255, v >> 8 & 255, v & 255);
            if (ChooseColorW(&cc)) { v = (uint32_t)GetRValue(cc.rgbResult) << 16 | (uint32_t)GetGValue(cc.rgbResult) << 8 | GetBValue(cc.rgbResult); each([&](Wallet& w) { w.color = v; }); }
        } else if (c >= ID_SIZE && c < ID_SIZE + 4) {
            static const int cx[] = {1, 2, 1, 2}, cy[] = {1, 1, 2, 2};
            each([&](Wallet& w) { w.cellsX = cx[c - ID_SIZE]; w.cellsY = cy[c - ID_SIZE]; });
        } else if (c == ID_SIZE + 4) each([&](Wallet& w) { auto z = bodySize(w); w.w = z.w; w.h = z.h; w.cellsX = w.cellsY = 0; });
        else if (c >= ID_BACK && c < ID_BACK + 3) each([&](Wallet& w) { w.back = c - ID_BACK; });
        else if (c >= ID_CLICK && c < ID_CLICK + 3) each([&](Wallet& w) { w.click = c - ID_CLICK; });
        else if (c == ID_SHOWNAME) { bool v = !shown().showName; each([&](Wallet& w) { w.showName = v; }); }
        else if (c == ID_CLEAROUT) { bool v = !shown().clearOutline; each([&](Wallet& w) { w.clearOutline = v; }); }
        else if (c == ID_TOALL) { // everything but the colour, which tells the wallets apart
            Look l = shown().look();
            for (auto& w : g_wallets) { l.color = w->color; w->look() = l; }
            changed = true;
            layoutTiles(sel, true);
            saveStore();
            toAll = true;
            redraw();
        } else if (c == ID_UNDO) {
            for (auto& b : before) if (auto w = findWallet(b.id)) {
                w->look() = b.w.look();
                w->name = b.w.name; w->monitor = b.w.monitor; w->fromRight = b.w.fromRight; w->fromBottom = b.w.fromBottom; w->dx = b.w.dx; w->dy = b.w.dy;
            }
            layoutTiles();
            saveStore();
            go(Page::Look, sel, all);
        }
    }
    void done() override { open = nullptr; saveStore(); delete this; }
};
MainDlg* MainDlg::open = nullptr;
static bool mainHook = (MainDlg_show = [](const std::wstring& id) { if (MainDlg::open) MainDlg::open->go(Page::Programs, id); }, true);
void openMain(Page p, const std::wstring& id, bool every) {
    refreshCell();
    if (auto d = MainDlg::open) {
        if (IsIconic(d->h)) ShowWindow(d->h, SW_RESTORE);
        SetForegroundWindow(d->h);
        if (!id.empty() || p != Page::Programs || d->page == Page::Settings) d->go(p, id, every);
        return;
    }
    auto d = new MainDlg;
    MainDlg::open = d;
    d->big = true; d->minW = 800; d->minH = 610;
    d->page = p; d->sel = id;
    d->create(APP_NAME, 900, 680, id.empty() ? nullptr : tileMonitor(id), L"", L"Name");
    IDropTarget* t = makeDropTarget(d->h, [] { auto d = MainDlg::open; return d && d->page == Page::Programs ? d->one() : WalletPtr(); }, [](bool on) { if (auto d = MainDlg::open) { d->dropHot = on; d->redraw(); } });
    RegisterDragDrop(d->h, t);
    t->Release();
    d->go(p, id, every);
    SetFocus(d->h);
}
void lookChangedOutside() {
    auto d = MainDlg::open;
    if (!d) return;
    if (!g_wallets.empty() && !findWallet(d->sel)) { d->go(d->page, g_wallets.front()->id, d->all); return; }
    if (d->page == Page::Look && d->edit && d->one() && GetFocus() != d->edit) { d->filling = true; SetWindowTextW(d->edit, d->one()->name.c_str()); d->filling = false; }
    d->redraw();
}

// ---- rename one program --------------------------------------------------
struct RenameDlg : Dlg {
    std::wstring wid, iid;
    bool reopen = false;
    void layout() override {
        field = {31, 50, W - 31, 70};
        hots = {{ID_OK, rectWH(W - 20 - 88, H - 52, 88, 34), true, !trimmed(edit ? editText() : L"x").empty()}, {ID_CANCEL, rectWH(W - 20 - 88 - 98, H - 52, 88, 34), true, true}};
    }
    void paint() override {
        gfx::text(L"Name in this wallet", rectWH(20, 18, W - 40, 18), {12.5f, 600, Align::Left, 1}, theme().text);
        drawField();
        auto w = findWallet(wid);
        button(ID_CANCEL, L"Cancel", false, 0);
        button(ID_OK, L"Save", true, w ? w->color : kColors[0]);
    }
    void edited() override { layout(); }
    void command(int c) override {
        if (c == ID_CANCEL) { close(); return; }
        if (c != ID_OK) return;
        auto n = trimmed(editText());
        if (n.empty()) return;
        auto id = wid;
        bool back = reopen;
        if (auto w = findWallet(wid)) for (auto& i : w->items) if (i.id == iid) i.name = n;
        saveStore();
        close();
        refreshWallet(id);
        lookChangedOutside();
        if (back) openWallet(id);
    }
    void done() override { delete this; }
};
void renameItem(WalletPtr w, const std::wstring& iid) {
    auto d = new RenameDlg;
    d->wid = w->id; d->iid = iid;
    d->reopen = panelOpenFor(w->id);
    std::wstring n;
    for (auto& i : w->items) if (i.id == iid) n = i.name;
    d->create(L"Rename", 380, 150, tileMonitor(w->id), n.c_str(), nullptr);
}

// ---- question ------------------------------------------------------------
struct AskDlg : Dlg {
    std::wstring title, text, check;
    std::vector<std::wstring> buttons;
    int cancel = 0, result = -1;
    bool checked = false, finished = false;
    float th = 0;
    uint32_t accent = kColors[0];
    void layout() override {
        hots.clear();
        if (!check.empty()) hots.push_back({ID_CHECK, rectWH(18, 58 + th, 60 + gfx::textWidth(check, {13}), 26), true, true});
        float x = W - 20;
        std::vector<Hot> b;
        for (int i = (int)buttons.size(); i--;) {
            float w = std::max(88.f, gfx::textWidth(buttons[i], {13, 600}) + 34);
            b.push_back({ID_BTN + i, rectWH(x - w, H - 52, w, 34), true, true});
            x -= w + 10;
        }
        hots.insert(hots.end(), b.rbegin(), b.rend());
    }
    void paint() override {
        Theme t = theme();
        gfx::text(title, rectWH(20, 18, W - 40, 24), {16, 600, Align::Left, 1}, t.text);
        gfx::text(text, rectWH(20, 48, W - 40, th), {13, 400, Align::Left, 6}, t.dim);
        if (!check.empty()) {
            tick(ID_CHECK, check, checked, kColors[0]);
        }
        for (int i = 0; i < (int)buttons.size(); ++i) button(ID_BTN + i, buttons[i], i == 0, accent);
    }
    void command(int c) override {
        if (c == ID_CHECK) { checked = !checked; redraw(); return; }
        result = c == ID_CANCEL ? cancel : c == ID_OK ? 0 : c - ID_BTN;
        close();
    }
    void done() override { finished = true; PostMessageW(g_main, WM_NULL, 0, 0); }
};
int askChoice(const std::wstring& title, const std::wstring& text, const std::vector<std::wstring>& b, int cancel, const std::wstring& check, bool* checked, bool danger) {
    AskDlg d;
    d.title = title; d.text = text; d.buttons = b; d.cancel = cancel; d.check = check;
    if (checked) d.checked = *checked;
    if (danger) { d.keys = true; d.accent = 0xB33745; d.focus = ID_BTN + cancel; } // Enter must not delete anything
    float w = std::max(420.f, gfx::textWidth(title, {16, 600}) + 44);
    d.th = std::ceil(gfx::textWidth(text, {13}) / ((w - 40) * .93f)) * 17;
    d.create(APP_NAME, w, 48 + d.th + (check.empty() ? 0 : 38) + 74, nullptr, nullptr, nullptr);
    MSG m;
    while (!d.finished) {
        int g = GetMessageW(&m, nullptr, 0, 0);
        if (g <= 0) { if (g == 0) PostQuitMessage((int)m.wParam); break; }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    if (d.h) { SetWindowLongPtrW(d.h, GWLP_USERDATA, 0); DestroyWindow(d.h); }
    if (checked) *checked = d.checked;
    return d.result < 0 ? cancel : d.result;
}

// ---- list of installed programs ------------------------------------------
static std::vector<Program> known, folders; // kept, so the list opens at once the next time
static bool scanning = false;
static void findRefresh();
static void scan();
static unsigned __stdcall scanThread(void*) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    auto v = new std::vector<Program>(shellx::listPrograms());
    PostMessageW(g_main, WM_APP_PROGRAMS, 0, (LPARAM)v);
    CoUninitialize();
    return 0;
}
static const float RH = 46, LT = 110;
struct PickDlg : Dlg {
    std::wstring wid;
    std::vector<int> shown;
    std::set<std::wstring> chosen; // targets
    int cur = -1;
    float scroll = 0, grabY = 0, grabS = 0;
    bool fold = false, reopen = false;     // showing folders; open the wallet afterwards
    const std::vector<Program>& src() const { return fold ? folders : known; }
    static PickDlg* open;
    float listH() const { return H - LT - 66; }
    float maxScroll() const { return std::max(0.f, shown.size() * RH - listH()); }
    RectF list() const { return {12, LT, W - 12, LT + listH()}; }
    bool has(const Program& p) const { // already in the wallet
        auto w = findWallet(wid);
        if (w) for (auto& i : w->items) if (!StrCmpIW(i.target.c_str(), p.target.c_str())) return true;
        return false;
    }
    void filter() {
        std::wstring t = trimmed(edit ? editText() : L"");
        shown.clear();
        std::vector<int> later;
        for (int i = 0; i < (int)src().size(); ++i) {
            const auto& n = src()[i].name;
            if (t.empty() || StrCmpNIW(n.c_str(), t.c_str(), (int)t.size()) == 0) shown.push_back(i); // begins with it: first
            else if (StrStrIW(n.c_str(), t.c_str()) || (fold && StrStrIW(src()[i].note.c_str(), t.c_str()))) later.push_back(i);
        }
        shown.insert(shown.end(), later.begin(), later.end());
        scroll = 0;
        cur = !t.empty() && !shown.empty() ? 0 : -1;
    }
    void layout() override {
        field = {50, 68, W - 31, 88};
        hots.clear();
        hots.push_back({ID_TAB, rectWH(20, 14, 110, 32), true, true});
        hots.push_back({ID_TAB + 1, rectWH(134, 14, 110, 32), true, true});
        scroll = clampf(scroll, 0, maxScroll());
        std::wstring ok = okText();
        float w = std::max(88.f, gfx::textWidth(ok, {13, 600}) + 36);
        hots.push_back({ID_OK, rectWH(W - 20 - w, H - 50, w, 34), true, !chosen.empty()});
        hots.push_back({ID_CANCEL, rectWH(W - 20 - w - 98, H - 50, 88, 34), true, true});
        hots.push_back({ID_BROWSE, rectWH(20, H - 50, 128, 34), true, true});
        RectF l = list();
        for (int i = std::max(0, (int)(scroll / RH)); i < (int)shown.size(); ++i) {
            RectF r = rectWH(l.l, l.t + i * RH - scroll, l.w() - 8, RH);
            if (r.t >= l.b) break;
            r.t = std::max(r.t, l.t); r.b = std::min(r.b, l.b);
            hots.push_back({ID_ROW + i, r, false, !has(src()[shown[i]])});
        }
    }
    std::wstring okText() const {
        size_t n = chosen.size(), f = 0;
        for (auto& p : folders) f += chosen.count(p.target);
        const wchar_t* what = f == 0 ? L" program" : f == n ? L" folder" : L" item";
        return n == 0 ? L"Add" : L"Add " + std::to_wstring(n) + what + (n == 1 ? L"" : L"s");
    }
    void paint() override {
        Theme t = theme();
        auto w = findWallet(wid);
        uint32_t col = w ? w->color : kColors[0], ac = t.dark ? mix(col, 0xFFFFFF, .35f) : col;
        RectF fr = field;
        field.l = 31;
        drawField();
        field = fr;
        drawGlyph(Glyph::Search, 36, 78, t.dim, 1);
        segment(ID_TAB, L"Programs", !fold, col);
        segment(ID_TAB + 1, L"Folders", fold, col);
        RectF l = list();
        if (shown.empty()) {
            bool wait = scanning && src().empty();
            gfx::text(wait ? L"One moment\x2026" : fold ? L"No folder matches" : L"No program matches", rectWH(30, l.t + 70, W - 60, 24), {15, 600, Align::Center, 1}, t.text);
            if (!wait) gfx::text(fold ? L"Try fewer letters, or use Browse folders to choose any folder on this PC or your network." : L"Try fewer letters, or use Browse files to find it yourself.", rectWH(30, l.t + 98, W - 60, 40), {12.5f, 400, Align::Center, 2}, t.dim);
        }
        gfx::clip(l);
        for (int i = std::max(0, (int)(scroll / RH)); i < (int)shown.size(); ++i) {
            RectF r = rectWH(l.l, l.t + i * RH - scroll, l.w() - 8, RH);
            if (r.t >= l.b) break;
            const Program& p = src()[shown[i]];
            bool in = has(p), on = chosen.count(p.target);
            if (on) gfx::fillRound(r.inset(0, 1.5f), 8, ac, t.dark ? .20f : .10f);
            else if (!in && (hot == ID_ROW + i || cur == i)) gfx::fillRound(r.inset(0, 1.5f), 8, t.dark ? 0xFFFFFF : 0x000000, .055f);
            if (cur == i && GetFocus() == edit) gfx::strokeRound(r.inset(0, 1.5f), 8, ac, .9f, 1.4f);
            std::wstring key = L"p:" + p.target;
            RectF ic = rectWH(r.l + 12, r.cy() - 14, 28, 28);
            if (iconReady(key)) gfx::image(key, ic, in ? .45f : 1);
            else { iconRequest(key, p.target, p.shell, L"", true); gfx::fillRound(ic, 6, t.dark ? 0xFFFFFF : 0x000000, .06f); }
            float tr = r.r - (in ? 116 : 48);
            if (p.note.empty()) gfx::text(p.name, {r.l + 54, r.t, tr, r.b}, {13.5f, 400, Align::Left, 1}, in ? t.dim : t.text, 1, true);
            else {
                gfx::text(p.name, {r.l + 54, r.t + 5, tr, r.t + 24}, {13.5f, 400, Align::Left, 1}, in ? t.dim : t.text);
                gfx::text(p.note, {r.l + 54, r.t + 24, tr, r.b}, {11.5f, 400, Align::Left, 1}, t.dim);
            }
            if (in) gfx::text(L"In this wallet", {r.r - 108, r.t, r.r - 10, r.b}, {12, 400, Align::Center, 1}, t.dim, 1, true);
            else {
                float cx = r.r - 24, cy = r.cy();
                if (on) {
                    gfx::fillCircle(cx, cy, 10, ac);
                    uint32_t k = onColor(ac);
                    gfx::line(cx - 4.2f, cy + .4f, cx - 1.2f, cy + 3.4f, k, 1, 1.9f);
                    gfx::line(cx - 1.2f, cy + 3.4f, cx + 4.4f, cy - 3.2f, k, 1, 1.9f);
                } else gfx::strokeCircle(cx, cy, 9.3f, t.dim, .75f, 1.4f);
            }
        }
        gfx::unclip();
        if (maxScroll() > 0) { RectF b = bar(); gfx::fillRound(b, 2, t.dark ? 0xFFFFFF : 0x000000, down == -1 ? .45f : .26f); }
        gfx::line(0, H - 66, W, H - 66, t.plateLine, 1, 1);
        button(ID_BROWSE, fold ? L"Browse folders\x2026" : L"Browse files\x2026", false, 0);
        button(ID_CANCEL, L"Cancel", false, 0);
        button(ID_OK, okText(), true, col);
    }
    RectF bar() const {
        RectF l = list();
        float k = std::max(36.f, l.h() * l.h() / (shown.size() * RH));
        return rectWH(l.r - 4, l.t + (l.h() - k) * (maxScroll() > 0 ? scroll / maxScroll() : 0), 4, k);
    }
    bool grab(float x, float y) override {
        RectF l = list();
        if (maxScroll() <= 0 || x < l.r - 10 || x > W || y < l.t || y > l.b) return false;
        RectF b = bar();
        if (y < b.t || y > b.b) { scroll = clampf((y - l.t - b.h() / 2) / (l.h() - b.h()), 0, 1) * maxScroll(); }
        grabY = y; grabS = scroll;
        redraw();
        return true;
    }
    void drag(float, float y) override {
        RectF b = bar();
        scroll = clampf(grabS + (y - grabY) / (list().h() - b.h()) * maxScroll(), 0, maxScroll());
        redraw();
    }
    void wheel(float n) override { scroll = clampf(scroll - n * RH * 2.5f, 0, maxScroll()); hot = 0; redraw(); }
    void edited() override { filter(); layout(); }
    void toggle(int i) {
        if (i < 0 || i >= (int)shown.size()) return;
        const auto& p = src()[shown[i]];
        if (has(p)) return;
        if (!chosen.erase(p.target)) chosen.insert(p.target);
        redraw();
    }
    bool key(WPARAM k) override {
        int n = (int)shown.size();
        if (k == VK_RETURN) {
            if (cur < 0) return false;
            toggle(cur);
            SendMessageW(edit, EM_SETSEL, 0, -1); // next search replaces this one
            if (trimmed(editText()).empty()) return true;
            return true;
        }
        if (!n) return true;
        int pg = std::max(1, (int)(listH() / RH) - 1);
        cur = k == VK_DOWN ? cur + 1 : k == VK_UP ? cur - 1 : k == VK_NEXT ? cur + pg : k == VK_PRIOR ? cur - pg : cur;
        cur = std::max(0, std::min(n - 1, cur));
        if (cur * RH < scroll) scroll = cur * RH;
        if ((cur + 1) * RH > scroll + listH()) scroll = (cur + 1) * RH - listH();
        redraw();
        return true;
    }
    void command(int c) override {
        if (c >= ID_ROW) { cur = -1; toggle(c - ID_ROW); return; }
        if (c == ID_TAB || c == ID_TAB + 1) { fold = c == ID_TAB + 1; hint = fold ? L"Search folders" : L"Search your programs"; SetWindowTextW(edit, L""); filter(); SetFocus(edit); redraw(); return; }
        if (c == ID_CANCEL) { close(); return; }
        auto w = findWallet(wid);
        std::vector<shellx::Added> v;
        if (c == ID_BROWSE) {
            for (auto& p : shellx::browse(h, fold)) { shellx::Added a; if (shellx::fromPath(p, a)) v.push_back(a); }
            if (v.empty()) return;
        } else if (c == ID_OK && chosen.empty()) return;
        for (auto list : {&known, &folders}) for (auto& p : *list) if (chosen.count(p.target)) {
            shellx::Added a;
            if (!shellx::fromProgram(p, a)) continue;
            if (auto img = iconGet(L"p:" + p.target); img && img->w) iconStore(a.item.id, img); // already loaded for the list
            v.push_back(a);
        }
        std::wstring id = wid;
        bool back = reopen;
        close();
        if (w && findWallet(id)) { addToWallet(w, v); if (back) openWallet(id); }
    }
    void done() override {
        open = nullptr;
        for (auto list : {&known, &folders}) for (auto& p : *list) iconForget(L"p:" + p.target); // give the memory back
        delete this;
    }
};
PickDlg* PickDlg::open = nullptr;
void pickPrograms(WalletPtr w, bool fold) {
    if (PickDlg::open) PickDlg::open->command(ID_CANCEL);
    scan();
    auto d = new PickDlg;
    PickDlg::open = d;
    d->wid = w->id;
    d->fold = fold;
    d->reopen = !MainDlg::open || panelOpenFor(w->id); // from the program window, the result shows there
    if (folders.empty() || fold) folders = shellx::listFolders();
    d->filter();
    d->create(L"Add to \x201C" + w->name + L"\x201D", 500, 640, tileMonitor(w->id), L"", fold ? L"Search folders" : L"Search your programs");
}
void pickerPrograms(std::vector<Program>* list) {
    std::unique_ptr<std::vector<Program>> p(list);
    scanning = false;
    known = std::move(*p);
    if (auto d = PickDlg::open) if (!d->fold) { float s = d->scroll; d->filter(); d->scroll = s; d->redraw(); }
    findRefresh();
}
void pickerIcon() { if (auto d = PickDlg::open) InvalidateRect(d->h, nullptr, FALSE); findRefresh(); }

// ---- quick search: any program, from anywhere ----------------------------
struct FindDlg : Dlg {
    struct Hit { std::wstring wallet, item, name, where, key; Program p; };
    std::vector<Hit> hits;
    int cur = 0;
    static FindDlg* open;
    static constexpr float FT = 62, FR = 46; static constexpr int MAX = 7;
    void filter() {
        std::wstring t = trimmed(edit ? editText() : L"");
        hits.clear();
        std::vector<std::pair<int, Hit>> v;
        std::set<std::wstring> had;
        auto rank = [&](const std::wstring& n) { // beginning of the name, beginning of a word, anywhere
            if (t.empty()) return 1;
            if (!StrCmpNIW(n.c_str(), t.c_str(), (int)t.size())) return 0;
            auto p = StrStrIW(n.c_str(), t.c_str());
            return !p ? -1 : p > n.c_str() && !IsCharAlphaNumericW(p[-1]) ? 1 : 2;
        };
        auto low = [](std::wstring s) { CharLowerBuffW(s.data(), (DWORD)s.size()); return s; };
        for (auto& w : g_wallets) for (auto& i : w->items) { int r = rank(i.name); if (r >= 0) { v.push_back({r * 1000000 - std::min(i.uses, 9999), {w->id, i.id, i.name, w->name, i.id, {}}}); had.insert(low(i.name)); } }
        if (!t.empty()) for (auto& p : known) { int r = rank(p.name); if (r >= 0 && had.insert(low(p.name)).second) v.push_back({r * 1000000 + 100000, {L"", L"", p.name, L"Not in a wallet", L"p:" + p.target, p}}); }
        std::stable_sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first < b.first; });
        for (auto& x : v) if (hits.size() < 60) hits.push_back(x.second);
        cur = 0;
    }
    int first() const { return std::max(0, cur - MAX + 1); }
    void layout() override {
        field = {50, 24, W - 31, 44};
        hots.clear();
        for (int i = 0; i < MAX && first() + i < (int)hits.size(); ++i) hots.push_back({ID_ROW + first() + i, rectWH(12, FT + i * FR, W - 24, FR), false, true});
    }
    void paint() override {
        Theme t = theme();
        RectF fr = field;
        field.l = 31; drawField(); field = fr;
        drawGlyph(Glyph::Search, 36, 34, t.dim, 1);
        if (hits.empty()) gfx::text(L"Nothing matches", rectWH(20, FT + 60, W - 40, 24), {15, 600, Align::Center, 1}, t.dim);
        for (auto& q : hots) {
            int i = q.id - ID_ROW;
            auto& x = hits[i];
            if (i == cur) gfx::fillRound(q.r.inset(0, 1.5f), 8, t.dark ? 0x7FA5F0 : kColors[0], t.dark ? .24f : .13f);
            else if (hot == q.id) gfx::fillRound(q.r.inset(0, 1.5f), 8, t.dark ? 0xFFFFFF : 0x000000, .05f);
            RectF ic = rectWH(q.r.l + 12, q.r.cy() - 14, 28, 28);
            if (iconReady(x.key)) gfx::image(x.key, ic);
            else { if (x.item.empty()) iconRequest(x.key, x.p.target, x.p.shell, L"", true); gfx::fillRound(ic, 6, 0x808080, .12f); }
            gfx::text(x.name, {q.r.l + 54, q.r.t + 5, q.r.r - 12, q.r.t + 24}, {13.5f, 400, Align::Left, 1}, t.text);
            gfx::text(x.where, {q.r.l + 54, q.r.t + 24, q.r.r - 12, q.r.b}, {11.5f, 400, Align::Left, 1}, t.dim);
        }
    }
    void edited() override { filter(); layout(); }
    bool key(WPARAM k) override {
        if (k == VK_RETURN) { run(cur); return true; }
        cur = k == VK_DOWN ? cur + 1 : k == VK_UP ? cur - 1 : k == VK_NEXT ? cur + MAX : cur - MAX;
        cur = std::max(0, std::min((int)hits.size() - 1, cur));
        redraw();
        return true;
    }
    void run(int i) {
        if (i < 0 || i >= (int)hits.size()) return;
        Hit x = hits[i];
        close();
        if (!x.item.empty()) { startItem(x.wallet, x.item); return; }
        Item it; it.name = x.name; it.target = x.p.target; it.shell = x.p.shell;
        shellx::launch(it, false, L"");
    }
    void command(int c) override { if (c == ID_CANCEL) close(); else if (c >= ID_ROW) run(c - ID_ROW); }
    void wheel(float n) override { key(n > 0 ? VK_UP : VK_DOWN); }
    void left() override { PostMessageW(h, WM_CLOSE, 0, 0); }
    void done() override { open = nullptr; if (!PickDlg::open) for (auto& p : known) iconForget(L"p:" + p.target); delete this; }
};
FindDlg* FindDlg::open = nullptr;
static void findRefresh() { if (auto d = FindDlg::open) { int c = d->cur; d->filter(); d->cur = std::min(c, std::max(0, (int)d->hits.size() - 1)); d->redraw(); } }
static void scan() {
    if (scanning) return;
    scanning = true;
    auto t = (HANDLE)_beginthreadex(nullptr, 0, scanThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t); else scanning = false;
}
void quickSearch() {
    if (FindDlg::open) { FindDlg::open->close(); return; } // the same keys close it again
    if (known.empty()) scan();
    auto d = new FindDlg;
    FindDlg::open = d;
    d->filter();
    d->create(L"Quick search", 460, FindDlg::FT + FindDlg::MAX * FindDlg::FR + 14, nullptr, L"", L"Type the name of a program or folder");
    SetWindowPos(d->h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
}
