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
    case WM_COMMAND: if (HIWORD(wp) == EN_CHANGE) { d->edited(); InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_ACTIVATE: if (LOWORD(wp) != WA_INACTIVE && d->edit && IsWindowVisible(d->edit) && !d->focus) { SetFocus(d->edit); return 0; } break;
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
        if (d->sliding) { d->sliding = 0; ReleaseCapture(); d->released(); InvalidateRect(h, nullptr, FALSE); return 0; }
        ReleaseCapture();
        InvalidateRect(h, nullptr, FALSE);
        if (i > 0 && d->at(x, y) == i) d->command(i);
        return 0;
    }
    case WM_MOUSEWHEEL: d->wheel(GET_WHEEL_DELTA_WPARAM(wp) / 120.f); return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) d->command(ID_CANCEL);
        else if (wp == VK_TAB) d->tab(GetKeyState(VK_SHIFT) < 0);
        else if ((wp == VK_RETURN || wp == VK_SPACE) && d->focus) d->command(d->focus);
        else if (wp == VK_RETURN) d->command(ID_OK);
        else if ((wp == VK_LEFT || wp == VK_RIGHT) && d->arrow(wp == VK_RIGHT ? 1 : -1)) {}
        else if ((wp == VK_LEFT || wp == VK_RIGHT) && d->focus) { // move inside a group (colours, sizes, buttons)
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
    DWORD st = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    RECT r{0, 0, (LONG)std::lround(W * s), (LONG)std::lround(H * s)};
    typedef BOOL(WINAPI * A)(LPRECT, DWORD, BOOL, DWORD, UINT);
    static A adj = (A)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "AdjustWindowRectExForDpi");
    if (!adj || !adj(&r, st, FALSE, WS_EX_APPWINDOW, (UINT)std::lround(s * 96))) AdjustWindowRectEx(&r, st, FALSE, WS_EX_APPWINDOW);
    int cw = r.right - r.left, ch = r.bottom - r.top;
    int cx = (mi.rcWork.left + mi.rcWork.right - cw) / 2, cy = (mi.rcWork.top + mi.rcWork.bottom - ch) / 2;
    ++openCount;
    h = CreateWindowExW(WS_EX_APPWINDOW, L"AppWalletDialog", title.c_str(), st, cx, cy, cw, ch, nullptr, nullptr, g_inst, nullptr);
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)this);
    BOOL dark = theme().dark;
    DwmSetWindowAttribute(h, 20, &dark, sizeof dark);
    layout();
    if (text) {
        edit = CreateWindowExW(0, L"EDIT", text, WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 10, 10, h, (HMENU)1, g_inst, nullptr);
        SetWindowSubclass(edit, editProc, 1, (DWORD_PTR)this);
        SendMessageW(edit, EM_SETLIMITTEXT, 80, 0);
        if (cue) SendMessageW(edit, EM_SETCUEBANNER, TRUE, (LPARAM)cue);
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
    auto sl = previewSlots(l, n ? n : 4, b);
    for (size_t i = 0; i < sl.size(); ++i) {
        if (n) gfx::image(w.items[i].id, sl[i]);
        else gfx::fillRound(sl[i], sl[i].w() * .26f, t.dark ? 0xFFFFFF : w.color, t.dark ? .16f : .17f);
    }
    if (w.showName) gfx::textHalo(name.empty() ? L"Name" : name, {std::max(box.l + 6, std::min(b.l - 6, b.cx() - 46)), b.b + 5, std::min(box.r - 6, std::max(b.r + 6, b.cx() + 46)), b.b + 38}, {12, 400, Align::Center, 2});
}
static bool sameSize(const Look& w, int x, int y) { return w.cellsX == x && w.cellsY == y; }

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
            lookChangedOutside();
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

// ---- look: one wallet or all of them -------------------------------------
// Every change shows on the desktop at once.
struct LookDlg : Dlg {
    static constexpr int S_W = 0, S_H = 1, S_CLEAR = 2, S_OUT = 3, S_CORNER = 4;
    std::wstring sel;        // wallet being changed, empty = all
    struct Was { std::wstring id; Wallet w; }; // look, name and place
    std::vector<Was> before; // for "Undo changes"
    bool filling = false, toAll = false, changed = false;
    float side = 0;          // scroll position of the list on the left
    static LookDlg* open;
    static constexpr float LW = 184, X0 = 208, X1 = 324, RH = 38;
    float top() const { return 20 + pvH() + 14; }
    float pvH() const { return clampf(H - 20 - 14 - 10 * RH - 78, 96, 170); }

    WalletPtr one() const { return findWallet(sel); }
    const Wallet& shown() const { auto w = one(); return w ? *w : *g_wallets.front(); }
    template <class F> void each(F f) {
        toAll = false; changed = true;
        if (auto w = one()) f(*w); else for (auto& w : g_wallets) f(*w);
        layoutTiles(sel, !sliding); // places are kept once the slider is let go
        redraw();
    }
    void released() override { layoutTiles(sel, true); redraw(); }
    void remember() { before.clear(); for (auto& w : g_wallets) { before.push_back({w->id, *w}); before.back().w.items.clear(); } }
    RectF row(int i) const { return rectWH(X0, top() + i * RH, W - X0 - 20, RH); }
    void layout() override {
        hots.clear(); sliders.clear();
        if (g_wallets.empty()) return;
        const Wallet& w = shown();
        field = {X1 + 11, row(0).t + 9, W - 31, row(0).t + 29};
        float listB = H - 66;
        side = clampf(side, 0, std::max(0.f, (g_wallets.size() + 1) * 36.f + 24 - listB));
        for (int i = 0; i <= (int)g_wallets.size(); ++i) {
            RectF r = rectWH(12, 14 + i * 36.f + (i ? 8 : 0) - side, LW - 24, 34);
            if (r.b > 4 && r.t < listB) hots.push_back({ID_SIDE + i, r, i == 0, true});
        }
        float y = row(1).t;
        for (int i = 0; i <= (int)kColors.size(); ++i) hots.push_back({ID_COLOR + i, rectWH(X1 + i * 28.6f, y + 6, 26, 26), i == 0, true});
        y = row(2).t;
        static const float sw[] = {58, 62, 58, 62, 64};
        float x = X1;
        for (int i = 0; i < 5; ++i) { hots.push_back({ID_SIZE + i, rectWH(x, y + 4, sw[i], 30), i == 0, true}); x += sw[i] + 4; }
        auto z = bodySize(w);
        auto px = [](float v) { return std::to_wstring(std::lround(v)) + L" px"; };
        auto pc = [](float v) { return std::to_wstring(std::lround(v * 100)) + L" %"; };
        float sr = W - 20 - 64;
        sliders = {
            {ID_SLIDER + S_W, {X1 - 4, row(3).t + 7, sr, row(3).b - 7}, 40, 480, z.w, px(z.w)},
            {ID_SLIDER + S_H, {X1 - 4, row(4).t + 7, sr, row(4).b - 7}, 40, 480, z.h, px(z.h)},
            {ID_SLIDER + S_CLEAR, {X1 - 4, row(5).t + 7, sr, row(5).b - 7}, 0, 1, w.clear, w.clear < .005f ? L"Off" : pc(w.clear)},
            {ID_SLIDER + S_OUT, {X1 - 4, row(6).t + 7, sr, row(6).b - 7}, 0, 20, w.outline, w.outline < .3f ? L"None" : px(w.outline)},
            {ID_SLIDER + S_CORNER, {X1 - 4, row(7).t + 7, sr, row(7).b - 7}, 0, 1, w.corner, pc(w.corner)},
        };
        for (auto& q : sliders) hots.push_back({q.id, q.r, true, true});
        for (int i = 0; i < 3; ++i) hots.push_back({ID_BACK + i, rectWH(X1 + i * 98.f, row(8).t + 4, 94, 30), i == 0, true});
        float mid = X1;
        hots.push_back({ID_SHOWNAME, rectWH(mid - 3, row(9).t + 6, 118, 26), true, true});
        hots.push_back({ID_CLEAROUT, rectWH(mid + 122, row(9).t + 6, W - 20 - mid - 122, 26), true, w.clear > 0});
        hots.push_back({ID_OK, rectWH(W - 20 - 88, H - 50, 88, 34), true, true});
        hots.push_back({ID_UNDO, rectWH(W - 20 - 88 - 122, H - 50, 112, 34), true, changed});
        if (one() && g_wallets.size() > 1) hots.push_back({ID_TOALL, rectWH(X0, H - 50, 186, 34), true, true});
    }
    void paint() override {
        if (g_wallets.empty()) return;
        Theme t = theme();
        const Wallet& w = shown();
        uint32_t col = w.color, ac = t.dark ? mix(col, 0xFFFFFF, .25f) : col;
        // left: what is being changed
        gfx::fillRound({0, 0, LW, H - 66}, 0, mix(t.window, t.dark ? 0xFFFFFF : 0x000000, .035f));
        gfx::line(LW, 0, LW, H - 66, t.plateLine, 1, 1);
        gfx::clip({0, 0, LW, H - 67});
        for (int i = 0; i <= (int)g_wallets.size(); ++i) {
            auto q = find(ID_SIDE + i);
            if (!q) continue;
            bool on = i == 0 ? !one() : g_wallets[i - 1]->id == sel;
            if (on) gfx::fillRound(q->r, 7, ac, t.dark ? .26f : .15f);
            else if (hot == q->id) gfx::fillRound(q->r, 7, t.dark ? 0xFFFFFF : 0x000000, .055f);
            if (i == 0) for (int k = 0; k < 4; ++k) gfx::fillRound(rectWH(q->r.l + 10 + (k % 2) * 8.f, q->r.cy() - 7.5f + (k / 2) * 8.f, 6.5f, 6.5f), 2, g_wallets[k % g_wallets.size()]->color);
            else { gfx::fillRound(rectWH(q->r.l + 10, q->r.cy() - 7.5f, 14.5f, 14.5f), 4, g_wallets[i - 1]->color); }
            gfx::text(i == 0 ? L"All wallets" : g_wallets[i - 1]->name, {q->r.l + 34, q->r.t, q->r.r - 6, q->r.b}, {13, on ? 600 : 400, Align::Left, 1}, t.text, 1, true);
            if (showFocus(q->id)) gfx::strokeRound(q->r, 7, t.text, .85f, 1.6f);
        }
        gfx::unclip();
        previewWallet(w, rectWH(X0, 20, W - X0 - 20, pvH()), w.name);
        auto label = [&](int i, const wchar_t* s, bool on = true) { RectF r = row(i); gfx::text(s, {r.l, r.t, X1 - 8, r.b}, {13, 400, Align::Left, 1}, on ? t.text : t.dim, 1, true); };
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
            if (last && !own) {
                gfx::strokeCircle(r.cx(), r.cy(), 11, t.dim, 1, 1.2f);
                gfx::line(r.cx() - 4.5f, r.cy(), r.cx() + 4.5f, r.cy(), t.text, 1, 1.5f);
                gfx::line(r.cx(), r.cy() - 4.5f, r.cx(), r.cy() + 4.5f, t.text, 1, 1.5f);
            }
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
        for (auto& q : sliders) slider(q, ac);
        segment(ID_BACK, L"Automatic", w.back == 0, col);
        segment(ID_BACK + 1, L"Light", w.back == 1, col);
        segment(ID_BACK + 2, L"Dark", w.back == 2, col);
        tick(ID_SHOWNAME, L"Show name", w.showName, ac);
        if (w.clear > 0) tick(ID_CLEAROUT, L"Transparent outline", w.clearOutline, ac);
        gfx::line(0, H - 66, W, H - 66, t.plateLine, 1, 1);
        button(ID_TOALL, toAll ? L"All wallets match now" : L"Use this look for all", false, 0);
        if (changed) button(ID_UNDO, L"Undo changes", false, 0);
        button(ID_OK, L"Done", true, col);
    }
    void select(const std::wstring& id) {
        sel = id;
        toAll = false;
        filling = true;
        if (auto w = one()) { SetWindowTextW(edit, w->name.c_str()); ShowWindow(edit, SW_SHOW); }
        else { if (GetFocus() == edit) SetFocus(h); ShowWindow(edit, SW_HIDE); }
        filling = false;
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
    }
    bool arrow(int d) override {
        for (auto& q : sliders) if (q.id == focus) {
            int k = q.id - ID_SLIDER;
            float step = k == S_W || k == S_H ? 5 : k == S_OUT ? .5f : .05f;
            slid(q.id, clampf(q.val + d * step, q.lo, q.hi));
            return true;
        }
        return false;
    }
    void wheel(float n) override { side -= n * 36; redraw(); }
    void command(int c) override {
        if (g_wallets.empty()) { close(); return; }
        if (c >= ID_SIDE && c < ID_ROW) { int i = c - ID_SIDE - 1; select(i < 0 || i >= (int)g_wallets.size() ? L"" : g_wallets[i]->id); }
        else if (c >= ID_COLOR && c < ID_COLOR + (int)kColors.size()) each([&](Wallet& w) { w.color = kColors[c - ID_COLOR]; });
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
        else if (c == ID_SHOWNAME) { bool v = !shown().showName; each([&](Wallet& w) { w.showName = v; }); }
        else if (c == ID_CLEAROUT) { bool v = !shown().clearOutline; each([&](Wallet& w) { w.clearOutline = v; }); }
        else if (c == ID_TOALL) { // everything but the colour, which tells the wallets apart
            Look l = shown().look();
            for (auto& w : g_wallets) { l.color = w->color; w->look() = l; }
            changed = true;
            layoutTiles(sel, true);
            toAll = true;
            redraw();
        } else if (c == ID_UNDO) {
            for (auto& b : before) if (auto w = findWallet(b.id)) {
                w->look() = b.w.look();
                w->name = b.w.name; w->monitor = b.w.monitor; w->fromRight = b.w.fromRight; w->fromBottom = b.w.fromBottom; w->dx = b.w.dx; w->dy = b.w.dy;
            }
            changed = false;
            layoutTiles();
            select(sel);
        } else if (c == ID_OK || c == ID_CANCEL) close(); // closing keeps the changes
    }
    void done() override {
        open = nullptr;
        saveStore();
        delete this;
    }
};
LookDlg* LookDlg::open = nullptr;
void editLook(const std::wstring& id) {
    if (g_wallets.empty()) { newWallet(); return; }
    refreshCell();
    if (auto d = LookDlg::open) { SetForegroundWindow(d->h); d->select(id); return; }
    auto d = new LookDlg;
    LookDlg::open = d;
    layoutTiles(L"", true); // start from where the wallets are now
    d->remember();
    d->sel = id;
    auto w = findWallet(id);
    d->create(L"Look of your wallets", 664, 648, w ? tileMonitor(id) : nullptr, w ? w->name.c_str() : L"", L"Name");
    d->select(id);
    SendMessageW(d->edit, EM_SETSEL, (WPARAM)-1, 0);
    d->focus = 0;
}
void lookChangedOutside() {
    auto d = LookDlg::open;
    if (!d) return;
    if (g_wallets.empty()) { d->close(); return; }
    if (!d->sel.empty() && !d->one()) d->select(L"");
    else d->redraw();
}

// ---- rename one program --------------------------------------------------
struct RenameDlg : Dlg {
    std::wstring wid, iid;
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
        if (auto w = findWallet(wid)) for (auto& i : w->items) if (i.id == iid) i.name = n;
        saveStore();
        close();
        openWallet(id);
    }
    void done() override { delete this; }
};
void renameItem(WalletPtr w, const std::wstring& iid) {
    auto d = new RenameDlg;
    d->wid = w->id; d->iid = iid;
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
static std::vector<Program> known; // kept, so the list opens at once the next time
static bool scanning = false;
static unsigned __stdcall scanThread(void*) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    auto v = new std::vector<Program>(shellx::listPrograms());
    PostMessageW(g_main, WM_APP_PROGRAMS, 0, (LPARAM)v);
    CoUninitialize();
    return 0;
}
static const float RH = 46, LT = 66;
struct PickDlg : Dlg {
    std::wstring wid;
    std::vector<int> shown;
    std::set<std::wstring> chosen; // targets
    int cur = -1;
    float scroll = 0, grabY = 0, grabS = 0;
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
        for (int i = 0; i < (int)known.size(); ++i) {
            const auto& n = known[i].name;
            if (t.empty() || StrCmpNIW(n.c_str(), t.c_str(), (int)t.size()) == 0) shown.push_back(i); // begins with it: first
            else if (StrStrIW(n.c_str(), t.c_str())) later.push_back(i);
        }
        shown.insert(shown.end(), later.begin(), later.end());
        scroll = 0;
        cur = !t.empty() && !shown.empty() ? 0 : -1;
    }
    void layout() override {
        field = {50, 25, W - 31, 45};
        hots.clear();
        scroll = clampf(scroll, 0, maxScroll());
        std::wstring ok = okText();
        float w = std::max(88.f, gfx::textWidth(ok, {13, 600}) + 36);
        hots.push_back({ID_OK, rectWH(W - 20 - w, H - 50, w, 34), true, !chosen.empty()});
        hots.push_back({ID_CANCEL, rectWH(W - 20 - w - 98, H - 50, 88, 34), true, true});
        hots.push_back({ID_BROWSE, rectWH(20, H - 50, 112, 34), true, true});
        RectF l = list();
        for (int i = std::max(0, (int)(scroll / RH)); i < (int)shown.size(); ++i) {
            RectF r = rectWH(l.l, l.t + i * RH - scroll, l.w() - 8, RH);
            if (r.t >= l.b) break;
            r.t = std::max(r.t, l.t); r.b = std::min(r.b, l.b);
            hots.push_back({ID_ROW + i, r, false, !has(known[shown[i]])});
        }
    }
    std::wstring okText() const { size_t n = chosen.size(); return n == 0 ? L"Add" : n == 1 ? L"Add 1 program" : L"Add " + std::to_wstring(n) + L" programs"; }
    void paint() override {
        Theme t = theme();
        auto w = findWallet(wid);
        uint32_t col = w ? w->color : kColors[0], ac = t.dark ? mix(col, 0xFFFFFF, .35f) : col;
        RectF fr = field;
        field.l = 31;
        drawField();
        field = fr;
        gfx::strokeCircle(35, 33.5f, 5.2f, t.dim, 1, 1.6f);
        gfx::line(39, 37.5f, 42.5f, 41, t.dim, 1, 1.6f);
        RectF l = list();
        if (shown.empty()) {
            bool wait = scanning && known.empty();
            gfx::text(wait ? L"Looking for your programs\x2026" : L"No program matches", rectWH(30, l.t + 70, W - 60, 24), {15, 600, Align::Center, 1}, t.text);
            if (!wait) gfx::text(L"Try fewer letters, or use Browse files to find it yourself.", rectWH(30, l.t + 98, W - 60, 40), {12.5f, 400, Align::Center, 2}, t.dim);
        }
        gfx::clip(l);
        for (int i = std::max(0, (int)(scroll / RH)); i < (int)shown.size(); ++i) {
            RectF r = rectWH(l.l, l.t + i * RH - scroll, l.w() - 8, RH);
            if (r.t >= l.b) break;
            const Program& p = known[shown[i]];
            bool in = has(p), on = chosen.count(p.target);
            if (on) gfx::fillRound(r.inset(0, 1.5f), 8, ac, t.dark ? .20f : .10f);
            else if (!in && (hot == ID_ROW + i || cur == i)) gfx::fillRound(r.inset(0, 1.5f), 8, t.dark ? 0xFFFFFF : 0x000000, .055f);
            if (cur == i && GetFocus() == edit) gfx::strokeRound(r.inset(0, 1.5f), 8, ac, .9f, 1.4f);
            std::wstring key = L"p:" + p.target;
            RectF ic = rectWH(r.l + 12, r.cy() - 14, 28, 28);
            if (iconReady(key)) gfx::image(key, ic, in ? .45f : 1);
            else { iconRequest(key, p.target, p.shell, L"", true); gfx::fillRound(ic, 6, t.dark ? 0xFFFFFF : 0x000000, .06f); }
            gfx::text(p.name, {r.l + 54, r.t, r.r - (in ? 116 : 48), r.b}, {13.5f, 400, Align::Left, 1}, in ? t.dim : t.text, 1, true);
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
        button(ID_BROWSE, L"Browse files\x2026", false, 0);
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
        const auto& p = known[shown[i]];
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
        if (c == ID_CANCEL) { close(); return; }
        auto w = findWallet(wid);
        std::vector<shellx::Added> v;
        if (c == ID_BROWSE) {
            for (auto& p : shellx::browse(h)) { shellx::Added a; if (shellx::fromPath(p, a)) v.push_back(a); }
            if (v.empty()) return;
        } else if (c == ID_OK && chosen.empty()) return;
        for (auto& p : known) if (chosen.count(p.target)) {
            shellx::Added a;
            if (!shellx::fromProgram(p, a)) continue;
            if (auto img = iconGet(L"p:" + p.target); img && img->w) iconStore(a.item.id, img); // already loaded for the list
            v.push_back(a);
        }
        std::wstring id = wid;
        close();
        if (w && findWallet(id)) { addToWallet(w, v); openWallet(id); }
    }
    void done() override {
        open = nullptr;
        for (auto& p : known) iconForget(L"p:" + p.target); // give the memory back
        delete this;
    }
};
PickDlg* PickDlg::open = nullptr;
void pickPrograms(WalletPtr w) {
    if (PickDlg::open) PickDlg::open->command(ID_CANCEL);
    if (!scanning) {
        scanning = true;
        auto t = (HANDLE)_beginthreadex(nullptr, 0, scanThread, nullptr, 0, nullptr);
        if (t) CloseHandle(t); else scanning = false;
    }
    auto d = new PickDlg;
    PickDlg::open = d;
    d->wid = w->id;
    d->filter();
    d->create(L"Add programs to \x201C" + w->name + L"\x201D", 500, 620, tileMonitor(w->id), L"", L"Search your programs");
}
void pickerPrograms(std::vector<Program>* list) {
    std::unique_ptr<std::vector<Program>> p(list);
    scanning = false;
    known = std::move(*p);
    if (auto d = PickDlg::open) { float s = d->scroll; d->filter(); d->scroll = s; d->redraw(); }
}
void pickerIcon() { if (auto d = PickDlg::open) InvalidateRect(d->h, nullptr, FALSE); }
