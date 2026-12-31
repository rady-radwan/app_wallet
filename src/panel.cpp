// The open wallet: grows out of its tile and shows every program icon
#include "common.h"
#include <dwmapi.h>

static const float CW = 98, CH = 104, ICON = 48, HEAD = 50, PADIN = 8, MARGIN = 44;

struct Panel {
    std::wstring id;
    HWND h = nullptr;
    Surface surf;
    float s = 1, SIDE = 6;   // SIDE: thickness of the outline
    RECT win{};              // window, pixels
    RectF T, P;              // tile and panel, in window units
    int cols = 3, rows = 1, vis = 1;
    float t = 0; int dir = 1; DWORD last = 0;
    float scroll = 0, scrollTo = 0;
    int hover = -1, down = -1, sel = -1, btn = 0, btnDown = 0; // btn: 1 add, 2 menu, 3 big add button, 4 title
    bool drag = false, track = false, closing = false, timer = false;
    float mx = 0, my = 0, gx = 0, gy = 0, px0 = 0, py0 = 0;
    std::vector<std::wstring> order;             // item order while dragging
    std::map<std::wstring, std::pair<float, float>> at; // animated positions
    HWND tip = nullptr; std::wstring tipText;

    WalletPtr w() const { return findWallet(id); }
    int count() const { auto x = w(); return x ? (int)x->items.size() : 0; }
    RectF plate() const { return {P.l + SIDE, P.t + HEAD, P.r - SIDE, P.b - SIDE}; }
    RectF cell(int i) const { RectF p = plate(); return rectWH(p.l + PADIN + (i % cols) * CW, p.t + PADIN + (i / cols) * CH, CW, CH); }
    RectF iconIn(const RectF& c) const { return rectWH(c.cx() - ICON / 2, c.t + 12, ICON, ICON); }
    RectF addBtn() const { return rectWH(P.r - 80, P.t + 9, 32, 32); }
    RectF menuBtn() const { return rectWH(P.r - 44, P.t + 9, 32, 32); }
    RectF bigBtn() const { RectF p = plate(); return rectWH(p.cx() - 74, p.b - 62, 148, 36); }
    float maxScroll() const { return std::max(0, rows - vis) * CH; }

    void layout();
    void draw();
    void tick();
    void animate() { if (!timer) { timer = true; last = GetTickCount(); SetTimer(h, 1, 10, nullptr); } }
    void close(bool now = false);
    int hit(float x, float y) const;
    void hotspot(float x, float y);
    void setTip(const std::wstring& s);
    void open(int i, bool admin, bool stay);
    void ensureVisible(int i);
    void updateOrder();
};
static std::vector<std::unique_ptr<Panel>> panels; // the last one that isn't closing is the open one
static bool hold = false;
static Panel* current() { for (auto& p : panels) if (!p->closing) return p.get(); return nullptr; }
bool panelOpen() { return current() != nullptr; }
bool panelExists(const std::wstring& id) { for (auto& p : panels) if (p->id == id) return true; return false; }
bool panelOpenFor(const std::wstring& id) { auto p = current(); return p && p->id == id; }
void panelHold(bool on) { hold = on; }
void raisePanels() { for (auto& p : panels) SetWindowPos(p->h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER); }
void closePanels() { for (auto& p : panels) p->close(); }

static bool animations() { BOOL b = TRUE; SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &b, 0); return b; }

void Panel::layout() {
    int n = count();
    if (auto x = w()) SIDE = panelSide(*x);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(tileMonitor(id), &mi);
    RECT a = mi.rcWork, tr = tileBodyPx(id);
    s = tileScale(id);
    float aw = (a.right - a.left) / s, ah = (a.bottom - a.top) / s;
    // even rows where possible: 4 -> 4x1, 6 -> 3x2, 8 -> 4x2, 9 -> 3x3, 12 -> 4x3, 15 -> 5x3
    cols = n <= 3 ? 3 : n == 4 ? 4 : n <= 6 ? 3 : n <= 8 ? 4 : n == 9 ? 3 : n <= 12 ? 4 : n <= 15 ? 5 : n == 16 ? 4 : n <= 20 ? 5 : 6;
    cols = std::max(2, std::min(cols, (int)((aw - 60) / CW)));
    rows = std::max(1, (n + cols - 1) / cols);
    vis = std::max(1, std::min({rows, 5, (int)((ah - HEAD - 60) / CH)}));
    float W = cols * CW + 2 * (SIDE + PADIN), H = HEAD + SIDE + 2 * PADIN + (n ? vis * CH : 172);
    // centred on the tile, kept inside the screen
    float cx = (tr.left + tr.right) / 2.f, cy = (tr.top + tr.bottom) / 2.f;
    float L = clampf(cx - W * s / 2, a.left + 10 * s, std::max(a.left + 10 * s, a.right - W * s - 10 * s));
    float U = clampf(cy - H * s / 2, a.top + 10 * s, std::max(a.top + 10 * s, a.bottom - H * s - 10 * s));
    L = std::round(L); U = std::round(U);
    float m = MARGIN * s;
    win.left = (LONG)floorf(std::min(L, (float)tr.left) - m);
    win.top = (LONG)floorf(std::min(U, (float)tr.top) - m);
    win.right = (LONG)ceilf(std::max(L + W * s, (float)tr.right) + m);
    win.bottom = (LONG)ceilf(std::max(U + H * s, (float)tr.bottom) + m);
    auto q = [&](float x, float y) { return std::pair<float, float>((x - win.left) / s, (y - win.top) / s); };
    auto t0 = q((float)tr.left, (float)tr.top), t1 = q((float)tr.right, (float)tr.bottom), p0 = q(L, U);
    T = {t0.first, t0.second, t1.first, t1.second};
    P = rectWH(p0.first, p0.second, W, H);
    scrollTo = clampf(scrollTo, 0, maxScroll());
    scroll = clampf(scroll, 0, maxScroll());
}

int Panel::hit(float x, float y) const {
    if (!plate().has(x, y)) return -1;
    y += scroll;
    for (int i = 0, n = count(); i < n; ++i) if (cell(i).inset(2).has(x, y)) return i;
    return -1;
}
void Panel::hotspot(float x, float y) {
    int b = addBtn().has(x, y) ? 1 : menuBtn().has(x, y) ? 2 : count() == 0 && bigBtn().has(x, y) ? 3 : 0;
    int i = b ? -1 : hit(x, y);
    if (b != btn || i != hover) {
        btn = b; hover = i;
        draw();
        auto w = this->w();
        std::wstring tt = b == 1 ? L"Add programs" : b == 2 ? L"Wallet options" : L"";
        if (i >= 0 && w && gfx::textTrimmed(w->items[i].name, CW - 10, {12, 400, Align::Center, 2})) tt = w->items[i].name;
        setTip(tt);
    }
}
void Panel::setTip(const std::wstring& txt) {
    if (!tip) {
        tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TRANSPARENT, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, h, nullptr, g_inst, nullptr);
        TOOLINFOW ti{};
        ti.cbSize = TTTOOLINFOW_V1_SIZE; ti.uFlags = TTF_SUBCLASS; ti.hwnd = h; ti.uId = 1; ti.lpszText = (LPWSTR)L"";
        GetClientRect(h, &ti.rect);
        SendMessageW(tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
        SendMessageW(tip, TTM_SETMAXTIPWIDTH, 0, (LPARAM)(320 * s));
    }
    if (tipText == txt) return;
    tipText = txt;
    TOOLINFOW ti{};
    ti.cbSize = TTTOOLINFOW_V1_SIZE; ti.hwnd = h; ti.uId = 1; ti.lpszText = (LPWSTR)tipText.c_str(); ti.hinst = g_inst;
    GetClientRect(h, &ti.rect);
    SendMessageW(tip, TTM_POP, 0, 0);
    SendMessageW(tip, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
    SendMessageW(tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
}

void Panel::draw() {
    auto w = this->w();
    if (!w || !h) return;
    Theme th = themeOf(*w);
    float e = closing ? smooth(0, 1, t) : 1 - powf(1 - t, 4);
    surf.ensure(win.right - win.left, win.bottom - win.top);
    gfx::begin(surf, s);
    RectF f = lerp(T, P, e), pl;
    if (w->showName) gfx::textHalo(w->name, tileLabel(T), {12, 400, Align::Center, 2}, 1 - smooth(0, .5f, e)); // the name under the tile fades out
    drawWalletShape(*w, f, e, T, 0, false, &pl);

    float ha = smooth(.5f, 1, e);
    uint32_t on = onColor(w->color);
    if (ha > 0) {
        RectF hb{f.l + 20, f.t, f.r - 92, f.t + HEAD};
        gfx::text(w->name, hb, {16, 600, Align::Left, 1}, on, ha, true);
        RectF a = addBtn(), m = menuBtn();
        float ox = f.r - P.r, oy = f.t - P.t;
        a = rectWH(a.l + ox, a.t + oy, 32, 32); m = rectWH(m.l + ox, m.t + oy, 32, 32);
        if (btn == 1) gfx::fillRound(a, 8, on, (btnDown == 1 ? .28f : .18f) * ha);
        if (btn == 2) gfx::fillRound(m, 8, on, (btnDown == 2 ? .28f : .18f) * ha);
        gfx::line(a.cx() - 6.5f, a.cy(), a.cx() + 6.5f, a.cy(), on, ha, 1.8f);
        gfx::line(a.cx(), a.cy() - 6.5f, a.cx(), a.cy() + 6.5f, on, ha, 1.8f);
        for (int i = -1; i <= 1; ++i) gfx::fillCircle(m.cx() + i * 6.f, m.cy(), 1.7f, on, ha);
    }

    int n = count();
    auto small = previewSlots(*w, n, T);
    if (!n) {
        float k = std::min(T.w(), T.h()) * .11f;
        uint32_t c = th.dark ? mix(w->color, 0xFFFFFF, .45f) : w->color;
        float a0 = 1 - smooth(0, .4f, e);
        if (a0 > 0) {
            gfx::line(pl.cx() - k, pl.cy(), pl.cx() + k, pl.cy(), c, a0, 2.4f);
            gfx::line(pl.cx(), pl.cy() - k, pl.cx(), pl.cy() + k, c, a0, 2.4f);
        }
        if (ha > 0) {
            RectF p = plate();
            gfx::text(L"This wallet is empty", rectWH(p.l + 12, p.t + 26, p.w() - 24, 22), {15, 600, Align::Center, 1}, th.text, ha);
            gfx::text(L"Drag icons from your desktop onto it, or choose from the programs on this PC.", rectWH(p.l + 26, p.t + 54, p.w() - 52, 50), {12.5f, 400, Align::Center, 3}, th.dim, ha);
            RectF b = bigBtn();
            gfx::fillRound(b, 8, btn == 3 ? mix(w->color, 0xFFFFFF, .12f) : w->color, ha);
            gfx::text(L"Add programs", b, {13, 600, Align::Center, 1}, on, ha, true);
        }
    }
    gfx::clip({pl.l, pl.t + (e >= 1 && scroll > 0 ? 1 : 0), pl.r, pl.b - 1});
    std::vector<int> seq;
    for (int i = 0; i < n; ++i) seq.push_back(i);
    if (drag) std::stable_partition(seq.begin(), seq.end(), [&](int i) { return i != down; }); // the lifted icon is drawn last
    for (int i : seq) {
        const Item& it = w->items[i];
        RectF c = cell(i);
        if (!drag) { auto a = at.find(it.id); if (a != at.end()) c = rectWH(a->second.first, a->second.second, CW, CH); }
        else {
            auto a = at.find(it.id);
            if (a != at.end()) c = rectWH(a->second.first, a->second.second, CW, CH);
        }
        bool lifted = drag && i == down;
        c.t -= scroll; c.b -= scroll;
        if (lifted) c = rectWH(mx - gx, my - gy, CW, CH);
        if (e >= 1 && (c.b < pl.t || c.t > pl.b)) continue;
        RectF end = iconIn(c), ic = end;
        float a = 1;
        if (e < 1) {
            RectF st;
            if (i < (int)small.size()) st = small[i];
            else { st = rectWH(T.cx() - 4, T.cy() - 4, 8, 8); a = smooth(.25f, .9f, e); }
            ic = lerp(st, end, e);
        }
        if (e >= 1 && !lifted) {
            if (i == down && i == hover) gfx::fillRound(c.inset(3), 9, th.dark ? 0xFFFFFF : 0x000000, .10f);
            else if (i == hover && !drag) gfx::fillRound(c.inset(3), 9, th.dark ? 0xFFFFFF : 0x000000, .055f);
            if (i == sel) gfx::strokeRound(c.inset(3), 9, th.dark ? mix(w->color, 0xFFFFFF, .4f) : w->color, 1, 2);
        }
        if (lifted) {
            gfx::shadow(c.inset(4), 10, 9, 4, .35f);
            gfx::fillRound(c.inset(4), 10, th.dark ? 0x2E3137 : 0xFFFFFF);
        }
        if (auto img = iconGet(it.id); img && img->w) gfx::image(it.id, ic, a, e < 1 ? ICON : 0);
        else if (img) { // no icon at all: first letter on a coloured square
            gfx::fillRound(ic, ic.w() * .22f, w->color, a);
            if (ic.w() > 30) gfx::text(it.name.substr(0, 1), ic, {ic.w() * .46f, 600, Align::Center, 1}, on, a, true);
        } else gfx::fillRound(ic, ic.w() * .22f, th.dark ? 0xFFFFFF : 0x000000, .07f * a);
        float la = smooth(.6f, 1, e);
        if (la > 0) gfx::text(it.name, rectWH(c.l + 5, end.b + 7, CW - 10, 32), {12, 400, Align::Center, 2}, th.text, la);
    }
    gfx::unclip();
    if (e >= 1 && rows > vis) { // scroll bar
        float H = pl.h() - 12, k = H * vis / rows, y = pl.t + 6 + (H - k) * (maxScroll() > 0 ? scroll / maxScroll() : 0);
        gfx::fillRound(rectWH(pl.r - 7, y, 3.5f, k), 1.75f, th.dark ? 0xFFFFFF : 0x000000, .28f);
    }
    gfx::end();
    gfx::present(h, surf, {win.left, win.top});
}

void Panel::updateOrder() {
    auto w = this->w();
    if (!w || !drag) return;
    RectF p = plate();
    float cx = mx - gx + CW / 2, cy = my - gy + CH / 2 + scroll;
    int c = (int)clampf(floorf((cx - p.l - PADIN) / CW), 0, cols - 1.f), r = (int)clampf(floorf((cy - p.t - PADIN) / CH), 0, rows - 1.f);
    int to = std::min(r * cols + c, count() - 1);
    std::wstring me = w->items[down].id;
    auto it = std::find(order.begin(), order.end(), me);
    if (it != order.end() && it - order.begin() != to) { order.erase(it); order.insert(order.begin() + to, me); animate(); }
}

void Panel::tick() {
    DWORD now = GetTickCount();
    float dt = std::min<DWORD>(now - last, 40) / 1000.f;
    last = now;
    bool busy = false;
    if ((dir > 0 && t < 1) || (dir < 0 && t > 0)) {
        t = animations() ? clampf(t + dir * dt / (dir > 0 ? .30f : .17f), 0, 1) : (dir > 0 ? 1.f : 0.f);
        busy = true;
    }
    if (fabsf(scrollTo - scroll) > .4f) { scroll += (scrollTo - scroll) * std::min(1.f, dt * 16); busy = true; } else scroll = scrollTo;
    if (auto w = this->w()) {
        if (drag) {
            RectF p = plate(); // scroll while holding an icon near the edge
            if (my < p.t + 24 && scrollTo > 0) { scrollTo = std::max(0.f, scrollTo - 420 * dt); updateOrder(); busy = true; }
            if (my > p.b - 24 && scrollTo < maxScroll()) { scrollTo = std::min(maxScroll(), scrollTo + 420 * dt); updateOrder(); busy = true; }
        }
        for (size_t i = 0; i < w->items.size(); ++i) {
            const auto& iid = w->items[i].id;
            int to = (int)i;
            if (drag) to = (int)(std::find(order.begin(), order.end(), iid) - order.begin());
            RectF c = cell(to);
            auto a = at.find(iid);
            if (a == at.end()) continue;
            float dx = c.l - a->second.first, dy = c.t - a->second.second;
            if (fabsf(dx) + fabsf(dy) < .5f) { if (drag) a->second = {c.l, c.t}; else at.erase(a); }
            else { float k = std::min(1.f, dt * 18); a->second.first += dx * k; a->second.second += dy * k; busy = true; }
        }
    }
    if (closing && t <= 0) {
        setTileOpen(id, false);
        KillTimer(h, 1);
        PostMessageW(h, WM_CLOSE, 0, 0);
        ShowWindow(h, SW_HIDE);
        return;
    }
    draw();
    if (!busy) { KillTimer(h, 1); timer = false; }
}
void Panel::close(bool now) {
    if (closing) return;
    closing = true; dir = -1;
    if (drag) { drag = false; at.clear(); }
    down = -1; hover = -1; btn = 0; sel = -1;
    scrollTo = scroll = 0;
    if (tip) { DestroyWindow(tip); tip = nullptr; }
    if (now) t = 0;
    animate();
}
void Panel::open(int i, bool admin, bool stay) {
    auto w = this->w();
    if (!w || i < 0 || i >= count()) return;
    shellx::launch(w->items[i], admin, w->id);
    if (!stay) close();
}
void Panel::ensureVisible(int i) {
    float y = (i / cols) * CH;
    if (y < scrollTo) scrollTo = y;
    if (y + CH > scrollTo + vis * CH) scrollTo = y + CH - vis * CH;
    animate();
}

static LRESULT CALLBACK panelProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto p = (Panel*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!p) return DefWindowProcW(h, m, wp, lp);
    float x = GET_X_LPARAM(lp) / p->s, y = GET_Y_LPARAM(lp) / p->s;
    if (p->closing && m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) return 0;
    switch (m) {
    case WM_TIMER: p->tick(); return 0;
    case WM_DPICHANGED: return 0;
    case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, IDC_ARROW)); return TRUE;
    case WM_CLOSE:
        if (!p->closing) { p->close(); return 0; }
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        RevokeDragDrop(h);
        DestroyWindow(h);
        for (size_t i = 0; i < panels.size(); ++i) if (panels[i].get() == p) { panels.erase(panels.begin() + i); break; }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && !hold) p->close();
        return 0;
    case WM_MOUSEMOVE:
        if (!p->track) { TRACKMOUSEEVENT e{sizeof e, TME_LEAVE, h, 0}; p->track = TrackMouseEvent(&e); }
        p->mx = x; p->my = y;
        if (p->t < 1) return 0;
        if (p->down >= 0 && !p->drag && (fabsf(x - p->px0) > 6 || fabsf(y - p->py0) > 6) && p->count() > 1) {
            p->drag = true;
            p->order.clear(); p->at.clear();
            auto w = p->w();
            for (int i = 0; i < p->count(); ++i) { RectF c = p->cell(i); p->order.push_back(w->items[i].id); p->at[w->items[i].id] = {c.l, c.t}; }
            RectF c = p->cell(p->down);
            p->gx = p->px0 - c.l; p->gy = p->py0 + p->scroll - c.t;
            p->hover = -1; p->setTip(L"");
        }
        if (p->drag) { p->updateOrder(); p->animate(); p->draw(); }
        else p->hotspot(x, y);
        return 0;
    case WM_MOUSELEAVE: p->track = false; if (p->hover >= 0 || p->btn) { p->hover = -1; p->btn = 0; p->draw(); } return 0;
    case WM_LBUTTONDOWN:
        if (!p->P.has(x, y)) { p->close(); return 0; }
        if (p->t < 1) return 0;
        p->hotspot(x, y);
        p->sel = -1; p->px0 = x; p->py0 = y;
        p->btnDown = p->btn; p->down = p->hover;
        SetCapture(h);
        p->draw();
        return 0;
    case WM_LBUTTONUP: {
        int d = p->down, b = p->btnDown;
        bool dr = p->drag;
        auto w = p->w();
        if (dr && w) { // drop the lifted icon in its new place
            std::wstring me = w->items[d].id;
            p->at[me] = {x - p->gx, y - p->gy + p->scroll};
            std::vector<Item> n;
            for (auto& i : p->order) for (auto& it : w->items) if (it.id == i) n.push_back(it);
            if (n.size() == w->items.size()) w->items = n;
            p->drag = false;
            saveStore();
        }
        p->down = -1; p->btnDown = 0;
        ReleaseCapture();
        if (dr) { p->animate(); if (w) refreshWallet(w->id); p->hotspot(x, y); return 0; }
        p->draw();
        if (d >= 0 && p->hit(x, y) == d) { p->open(d, false, GetKeyState(VK_CONTROL) < 0); return 0; }
        if (!b || !w) return 0;
        if (b == 1 && p->addBtn().has(x, y)) pickPrograms(w);
        else if (b == 3 && p->bigBtn().has(x, y)) pickPrograms(w);
        else if (b == 2 && p->menuBtn().has(x, y)) {
            RectF r = p->menuBtn();
            showWalletMenu(w, {p->win.left + (int)(r.l * p->s), p->win.top + (int)((r.b + 4) * p->s)}, h);
        }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (p->drag) { p->drag = false; p->animate(); }
        p->down = -1; p->btnDown = 0;
        return 0;
    case WM_LBUTTONDBLCLK: return 0;
    case WM_RBUTTONUP: {
        if (!p->P.has(x, y)) { p->close(); return 0; }
        int i = p->hit(x, y);
        POINT c; GetCursorPos(&c);
        auto w = p->w();
        if (!w) return 0;
        if (i >= 0) showItemMenu(w, w->items[i].id, c, h); else showWalletMenu(w, c, h);
        return 0;
    }
    case WM_MOUSEWHEEL:
        p->scrollTo = clampf(p->scrollTo - GET_WHEEL_DELTA_WPARAM(wp) / 120.f * CH * .9f, 0, p->maxScroll());
        p->hover = -1;
        p->animate();
        return 0;
    case WM_KEYDOWN: {
        int n = p->count();
        auto w = p->w();
        if (wp == VK_ESCAPE) { p->close(); return 0; }
        if (!n || !w) { if (wp == VK_RETURN && w) pickPrograms(w); return 0; }
        int o = p->sel;
        switch (wp) {
        case VK_RIGHT: case VK_TAB: p->sel = o < 0 ? 0 : (o + 1) % n; break;
        case VK_LEFT: p->sel = o < 0 ? n - 1 : (o + n - 1) % n; break;
        case VK_DOWN: p->sel = o < 0 ? 0 : std::min(n - 1, o + p->cols); break;
        case VK_UP: p->sel = o < 0 ? 0 : std::max(0, o - p->cols); break;
        case VK_HOME: p->sel = 0; break;
        case VK_END: p->sel = n - 1; break;
        case VK_RETURN: if (o >= 0) p->open(o, false, GetKeyState(VK_CONTROL) < 0); return 0;
        case VK_F2: if (o >= 0) renameItem(w, w->items[o].id); return 0;
        case VK_APPS: if (o >= 0) { RectF c = p->cell(o); showItemMenu(w, w->items[o].id, {p->win.left + (int)(c.cx() * p->s), p->win.top + (int)((c.cy() - p->scroll) * p->s)}, h); } return 0;
        default: return 0;
        }
        p->ensureVisible(p->sel);
        p->draw();
        return 0;
    }
    case WM_CHAR: { // type a letter to jump to a program
        auto w = p->w();
        int n = p->count();
        if (!w || wp <= 32) return 0;
        for (int k = 1; k <= n; ++k) {
            int i = ((p->sel < 0 ? -1 : p->sel) + k + n) % n;
            wchar_t a[2] = {(wchar_t)wp, 0};
            if (StrCmpNIW(w->items[i].name.c_str(), a, 1) == 0) { p->sel = i; p->ensureVisible(i); p->draw(); break; }
        }
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

void openWallet(const std::wstring& id) {
    auto w = findWallet(id);
    if (!w) return;
    if (panelOpenFor(id)) return;
    closePanels();
    for (size_t i = panels.size(); i--;) if (panels[i]->id == id) { // still closing: finish at once
        HWND ph = panels[i]->h;
        SetWindowLongPtrW(ph, GWLP_USERDATA, 0);
        RevokeDragDrop(ph);
        DestroyWindow(ph);
        panels.erase(panels.begin() + i);
        setTileOpen(id, false);
    }
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW c{sizeof c};
        c.lpfnWndProc = panelProc; c.hInstance = g_inst; c.lpszClassName = L"AppWalletPanel";
        c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassExW(&c);
        reg = true;
    }
    requestIcons(*w);
    auto up = std::make_unique<Panel>();
    Panel* p = up.get();
    p->id = id;
    p->layout();
    p->h = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"AppWalletPanel", w->name.c_str(), WS_POPUP, p->win.left, p->win.top,
        p->win.right - p->win.left, p->win.bottom - p->win.top, g_main, nullptr, g_inst, nullptr);
    SetWindowLongPtrW(p->h, GWLP_USERDATA, (LONG_PTR)p);
    IDropTarget* d = makeDropTarget(p->h, [id] { return findWallet(id); }, [](bool) {});
    RegisterDragDrop(p->h, d);
    d->Release();
    panels.push_back(std::move(up));
    p->draw();
    hold = true; // activation changes while it appears are ours
    ShowWindow(p->h, SW_SHOW);
    SetForegroundWindow(p->h);
    SetFocus(p->h);
    hold = false;
    setTileOpen(id, true);
    p->animate();
}
void panelRefresh(const std::wstring& id) {
    auto p = current();
    if (!p || p->id != id) return;
    if (!p->w()) { p->close(true); return; }
    if (!p->drag) {
        if (p->t >= 1) { // icons glide to their new places when the panel changes size
            p->layout();
            p->sel = std::min(p->sel, p->count() - 1);
            p->hover = -1;
        } else p->layout();
    }
    p->draw();
    if (p->tip) { DestroyWindow(p->tip); p->tip = nullptr; p->tipText.clear(); }
}
