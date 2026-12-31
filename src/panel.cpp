// The open wallet: grows out of its tile and shows every program, with a ribbon of tools on top
#include "common.h"

static const float TITLE = 44, RIBBON = 50, PADIN = 8, MARGIN = 44;

enum { B_NONE, B_PIN, B_MENU, B_CLOSE, B_TITLE, B_PROGRAMS, B_FOLDER, B_RENAME, B_REMOVE, B_SORT, B_LOOK, B_FILE, B_ALL, B_BIG, B_UNDO, B_DONE };
struct Btn { int id; RectF r; Glyph g; const wchar_t *label, *tip; };

struct Panel {
    std::wstring id;
    HWND h = nullptr;
    Surface surf;
    float s = 1, SIDE = 6;   // SIDE: thickness of the outline
    float ICON = 48, CW = 98, CH = 104;
    RECT win{};              // window, pixels
    RectF T, P;              // tile and panel, in window units
    int cols = 3, rows = 1, vis = 1, keepCols = 0, keepVis = 0; // keep: size held while icons are being removed
    float t = 0; int dir = 1; DWORD last = 0;
    float scroll = 0, scrollTo = 0;
    int hover = -1, down = -1, sel = -1, btn = 0, btnDown = 0;
    bool drag = false, track = false, closing = false, timer = false;
    bool pinned = false, removing = false;
    bool own = false; float ox = 0, oy = 0;      // moved or resized by the person: corner in pixels
    int edge = 0; bool moving = false; POINT from{}; RectF was{}; // was: the panel in pixels when that began
    float mx = 0, my = 0, gx = 0, gy = 0, px0 = 0, py0 = 0;
    std::vector<std::wstring> order;             // item order while dragging
    std::map<std::wstring, std::pair<float, float>> at; // animated positions
    std::map<std::wstring, float> pop;           // how far an icon has popped out
    std::wstring find;                           // letters typed to find a program
    std::vector<Btn> btns;
    HWND edit = nullptr;                         // the name while it is being changed
    HFONT font = nullptr; HBRUSH brush = nullptr;
    Tip tip;

    ~Panel() { if (font) DeleteObject(font); if (brush) DeleteObject(brush); }
    WalletPtr w() const { return findWallet(id); }
    int count() const { auto x = w(); return x ? (int)x->items.size() : 0; }
    RectF plate() const { return {P.l + SIDE, P.t + panelHead(), P.r - SIDE, P.b - SIDE}; }
    RectF cell(int i) const { RectF p = plate(); return rectWH(p.l + PADIN + (i % cols) * CW, p.t + PADIN + (i / cols) * CH, CW, CH); }
    RectF iconIn(const RectF& c) const { return rectWH(c.cx() - ICON / 2, c.t + 12, ICON, ICON); }
    RectF titleBox() const { return {P.l + 18, P.t + 6, P.r - 116, P.t + TITLE - 4}; }
    float maxScroll() const { return std::max(0, rows - vis) * CH; }
    ULONGLONG undoTill = 0;                       // "Undo" is offered until then
    bool bar() const { return removing || (GetTickCount64() < undoTill && canUndoRemove(id)); } // the line at the bottom with "Undo"
    float foot() const { return removing ? 40.f : 0.f; }
    RectF barBox() const { RectF p = plate(); return {p.l + 8, p.b - 42, p.r - 8, p.b - 8}; }
    bool match(const Item& i) const { return find.empty() || StrStrIW(i.name.c_str(), find.c_str()); }

    void layout();
    void buttons();
    void draw();
    void tick();
    void animate() { if (!timer) { timer = true; last = GetTickCount(); SetTimer(h, 1, 10, nullptr); } }
    void close(bool now = false);
    int hit(float x, float y) const;
    int edgeAt(float x, float y) const;
    void hotspot(float x, float y);
    void open(int i, bool admin);
    void ensureVisible(int i);
    void updateOrder();
    void command(int b);
    void rename();
    void endRename(bool keep);
    void typed(wchar_t c);
    void adjust(POINT c);
};
static std::vector<std::unique_ptr<Panel>> panels;
static bool hold = false;
static Panel* panelOf(const std::wstring& id) { for (auto& p : panels) if (!p->closing && p->id == id) return p.get(); return nullptr; }
bool panelOpen() { for (auto& p : panels) if (!p->closing) return true; return false; }
bool panelExists(const std::wstring& id) { for (auto& p : panels) if (p->id == id) return true; return false; }
bool panelOpenFor(const std::wstring& id) { return panelOf(id) != nullptr; }
void panelHold(bool on) { hold = on; }
void raisePanels() { for (auto& p : panels) SetWindowPos(p->h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER); }
void closePanels() { for (auto& p : panels) if (!p->pinned) p->close(); }

static bool animations() { BOOL b = TRUE; SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &b, 0); return b; }

void Panel::layout() {
    int n = count();
    auto x = w();
    RectF oldP = P;
    if (x) { SIDE = panelSide(*x); ICON = x->openIcon; }
    CW = std::max(84.f, ICON + 50); CH = ICON + 56;
    HMONITOR mon = tileMonitor(id);
    if (own) mon = MonitorFromPoint({(LONG)ox + 40, (LONG)oy + 20}, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof mi};
    GetMonitorInfoW(mon, &mi);
    RECT a = mi.rcWork, tr = tileBodyPx(id);
    s = tileScale(id);
    float aw = (a.right - a.left) / s, ah = (a.bottom - a.top) / s, HEAD = panelHead();
    // even rows where possible: 4 -> 4x1, 6 -> 3x2, 8 -> 4x2, 9 -> 3x3, 12 -> 4x3, 15 -> 5x3
    cols = n <= 3 ? 3 : n == 4 ? 4 : n <= 6 ? 3 : n <= 8 ? 4 : n == 9 ? 3 : n <= 12 ? 4 : n <= 15 ? 5 : n == 16 ? 4 : n <= 20 ? 5 : 6;
    if (x && x->openCols) cols = x->openCols;
    int least = (int)ceilf(294 / CW); // room for the ribbon
    cols = std::max(least, std::min(cols, (int)((aw - 60) / CW)));
    if (removing && keepCols) cols = keepCols;
    rows = std::max(1, (n + cols - 1) / cols);
    vis = x && x->openRows ? x->openRows : std::min(rows, 5);
    if (removing && keepVis) vis = keepVis;
    vis = std::max(1, std::min(vis, (int)((ah - HEAD - 60) / CH)));
    float W = cols * CW + 2 * (SIDE + PADIN), H = HEAD + SIDE + 2 * PADIN + foot() + (n || (removing && keepVis) ? vis * CH : 178);
    float L, U;
    if (own) { L = ox; U = oy; }
    else { L = (tr.left + tr.right) / 2.f - W * s / 2; U = (tr.top + tr.bottom) / 2.f - H * s / 2; } // centred on the tile
    float in = own ? 0 : 10 * s;
    L = std::round(clampf(L, a.left + in, std::max(a.left + in, a.right - W * s - in)));
    U = std::round(clampf(U, a.top + in, std::max(a.top + in, a.bottom - H * s - in)));
    ox = L; oy = U;
    float m = MARGIN * s;
    RectF all{L, U, L + W * s, U + H * s};
    if (t < 1 || closing) all = {std::min(all.l, (float)tr.left), std::min(all.t, (float)tr.top), std::max(all.r, (float)tr.right), std::max(all.b, (float)tr.bottom)};
    win = {(LONG)floorf(all.l - m), (LONG)floorf(all.t - m), (LONG)ceilf(all.r + m), (LONG)ceilf(all.b + m)};
    auto q = [&](float x, float y) { return std::pair<float, float>((x - win.left) / s, (y - win.top) / s); };
    auto t0 = q((float)tr.left, (float)tr.top), t1 = q((float)tr.right, (float)tr.bottom), p0 = q(L, U);
    T = {t0.first, t0.second, t1.first, t1.second};
    P = rectWH(p0.first, p0.second, W, H);
    for (auto& k : at) { k.second.first += P.l - oldP.l; k.second.second += P.t - oldP.t; }
    scrollTo = clampf(scrollTo, 0, maxScroll());
    scroll = clampf(scroll, 0, maxScroll());
    buttons();
}
void Panel::buttons() {
    btns.clear();
    float y = P.t + 8;
    btns.push_back({B_CLOSE, rectWH(P.r - 38, y, 28, 28), Glyph::Close, nullptr, L"Close (Esc)"});
    btns.push_back({B_MENU, rectWH(P.r - 70, y, 28, 28), Glyph::More, nullptr, L"More options"});
    btns.push_back({B_PIN, rectWH(P.r - 102, y, 28, 28), Glyph::Pin, nullptr, pinned ? L"Pinned: stays open" : L"Keep this open"});
    btns.push_back({B_TITLE, titleBox(), Glyph::Rename, nullptr, L"Click to rename, drag to move"});
    if (g_settings.ribbon) {
        static const Btn k[] = {
            {B_PROGRAMS, {}, Glyph::Programs, L"Programs", L"Add programs"}, {B_FOLDER, {}, Glyph::Folder, L"Folder", L"Add folders"},
            {B_RENAME, {}, Glyph::Rename, L"Rename", L"Rename this wallet"}, {B_REMOVE, {}, Glyph::Remove, L"Remove", L"Remove icons from this wallet"},
            {B_SORT, {}, Glyph::Sort, L"Sort", L"Sort the icons"}, {B_LOOK, {}, Glyph::Look, L"Look", L"Color, size, transparency\x2026"},
            {B_FILE, {}, Glyph::File, L"File", L"Add a file"}, {B_ALL, {}, Glyph::OpenAll, L"Start all", L"Start everything in this wallet"}};
        int n = P.w() > 8 * 58 + 16 ? 8 : 6; // the last two only where there is room
        float w = std::min(62.f, (P.w() - 16) / n), x = P.l + 8;
        for (int i = 0; i < n; ++i) {
            auto b = k[i];
            b.r = rectWH(x, P.t + TITLE - 2, w, RIBBON - 2); btns.push_back(b); x += w;
        }
    }
    if (!count()) { RectF p = plate(); btns.push_back({B_BIG, rectWH(p.cx() - 74, p.b - 60, 148, 36), Glyph::Plus, nullptr, L""}); }
    if (bar()) {
        RectF b = barBox();
        if (removing) btns.push_back({B_DONE, rectWH(b.r - 62, b.t + 4, 56, 26), Glyph::Close, nullptr, L""});
        if (canUndoRemove(id)) btns.push_back({B_UNDO, rectWH(b.r - (removing ? 124 : 62), b.t + 4, 56, 26), Glyph::Undo, nullptr, L"Put it back"});
    }
}

int Panel::hit(float x, float y) const {
    if (!plate().has(x, y) || (bar() && barBox().has(x, y))) return -1;
    y += scroll;
    for (int i = 0, n = count(); i < n; ++i) if (cell(i).inset(2).has(x, y)) return i;
    return -1;
}
int Panel::edgeAt(float x, float y) const { // 1 left, 2 right, 4 top, 8 bottom
    if (!P.inset(-6).has(x, y) || !count()) return 0;
    const float in = 5, c = 14;
    int e = (x < P.l + in ? 1 : x > P.r - in ? 2 : 0) | (y < P.t + in ? 4 : y > P.b - in ? 8 : 0);
    if (e) {
        if (x < P.l + c) e |= 1; else if (x > P.r - c) e |= 2;
        if (y < P.t + c) e |= 4; else if (y > P.b - c) e |= 8;
    }
    return e;
}
void Panel::hotspot(float x, float y) {
    int b = 0;
    const wchar_t* tt = L"";
    if (!edgeAt(x, y)) for (auto& q : btns) if (q.r.has(x, y)) { b = q.id; tt = q.tip; if (b != B_TITLE) break; }
    int i = b ? -1 : hit(x, y);
    if (b == btn && i == hover) return;
    btn = b; hover = i;
    animate();
    draw();
    auto w = this->w();
    std::wstring s2 = tt;
    if (i >= 0 && w && gfx::textTrimmed(w->items[i].name, CW - 10, {12, 400, Align::Center, 2})) s2 = w->items[i].name;
    tip.set(h, s2, s);
}

void Panel::draw() {
    auto w = this->w();
    if (!w || !h) return;
    Theme th = themeOf(*w);
    float e = closing ? smooth(0, 1, t) : 1 - powf(1 - t, 4);
    surf.ensure(win.right - win.left, win.bottom - win.top);
    gfx::begin(surf, s);
    RectF f = lerp(T, P, e), pl;
    if (e >= 1) gfx::fillRound(P.inset(-5), 0, 0x808080, .006f); // invisible: lets the mouse take hold of the edges
    if (w->showName) gfx::textHalo(w->name, tileLabel(T), {12, 400, Align::Center, 2}, 1 - smooth(0, .5f, e)); // the name under the tile fades out
    drawWalletShape(*w, f, e, T, 0, false, &pl);

    float ha = smooth(.5f, 1, e), ox = f.l - P.l, oxr = f.r - P.r, oy = f.t - P.t;
    uint32_t on = onColor(w->color);
    if (ha > 0) {
        RectF hb = titleBox();
        hb.l += ox; hb.r += oxr; hb.t += oy; hb.b += oy;
        if (!find.empty()) {
            drawGlyph(Glyph::Search, hb.l + 8, hb.cy(), on, ha);
            gfx::text(find, {hb.l + 24, hb.t, hb.r, hb.b}, {16, 600, Align::Left, 1}, on, ha, true);
        } else if (!edit) {
            if (btn == B_TITLE) gfx::fillRound({hb.l - 8, hb.t, std::min(hb.r, hb.l + gfx::textWidth(w->name, {16, 600}) + 10), hb.b}, 7, on, .14f * ha);
            gfx::text(w->name, hb, {16, 600, Align::Left, 1}, on, ha, true);
        }
        for (auto& b : btns) {
            if (b.id == B_TITLE || b.id >= B_BIG) continue;
            RectF r = b.r;
            bool right = !b.label;
            r.l += right ? oxr : ox; r.r += right ? oxr : ox; r.t += oy; r.b += oy;
            bool act = (b.id == B_REMOVE && removing) || (b.id == B_PIN && pinned);
            if (btn == b.id || act) gfx::fillRound(b.label ? r.inset(1.5f, 1) : r, 7, on, (act ? .30f : btnDown == b.id ? .28f : .16f) * ha);
            if (b.label) {
                drawGlyph(b.g, r.cx(), r.t + 16, on, ha, act);
                gfx::text(b.label, {r.l, r.t + 29, r.r, r.b}, {11, 400, Align::Center, 1}, on, ha);
            } else drawGlyph(b.g, r.cx(), r.cy(), on, ha, act);
        }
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
            gfx::text(L"This wallet is empty", rectWH(p.l + 12, p.t + 24, p.w() - 24, 22), {15, 600, Align::Center, 1}, th.text, ha);
            gfx::text(L"Drag icons or folders from your desktop onto it, or choose from the programs on this PC.", rectWH(p.l + 22, p.t + 52, p.w() - 44, 52), {12.5f, 400, Align::Center, 3}, th.dim, ha);
            for (auto& b : btns) if (b.id == B_BIG) {
                gfx::fillRound(b.r, 8, btn == B_BIG ? mix(w->color, 0xFFFFFF, .12f) : w->color, ha);
                gfx::text(L"Add programs", b.r, {13, 600, Align::Center, 1}, on, ha, true);
            }
        }
    }
    gfx::clip({pl.l, pl.t + (e >= 1 && scroll > 0 ? 1 : 0), pl.r, pl.b - 1 - foot()});
    std::vector<int> seq;
    for (int i = 0; i < n; ++i) seq.push_back(i);
    if (drag) std::stable_partition(seq.begin(), seq.end(), [&](int i) { return i != down; }); // the lifted icon is drawn last
    for (int i : seq) {
        const Item& it = w->items[i];
        RectF c = cell(i);
        if (auto a = at.find(it.id); a != at.end()) c = rectWH(a->second.first, a->second.second, CW, CH);
        bool lifted = drag && i == down;
        c.t -= scroll; c.b -= scroll;
        if (lifted) c = rectWH(mx - gx, my - gy, CW, CH);
        if (e >= 1 && (c.b < pl.t || c.t > pl.b)) continue;
        RectF end = iconIn(c), ic = end;
        float a = match(it) ? 1.f : .16f;
        auto pp = pop.find(it.id);
        float grow = pp == pop.end() ? 0 : pp->second;
        if (grow > 0) ic = ic.inset(-ICON * .06f * grow);
        if (e < 1) {
            RectF st;
            if (i < (int)small.size()) st = small[i];
            else { st = rectWH(T.cx() - 4, T.cy() - 4, 8, 8); a = smooth(.25f, .9f, e); }
            ic = lerp(st, end, e);
        }
        if (e >= 1 && !lifted) {
            if (i == down && i == hover) gfx::fillRound(c.inset(3), 9, th.dark ? 0xFFFFFF : 0x000000, .10f);
            else if (i == hover && !drag) gfx::fillRound(c.inset(3), 9, removing ? 0xD0394A : th.dark ? 0xFFFFFF : 0x000000, removing ? .16f : .055f);
            if (i == sel) gfx::strokeRound(c.inset(3), 9, th.dark ? mix(w->color, 0xFFFFFF, .4f) : w->color, 1, 2);
        }
        if (lifted) {
            gfx::shadow(c.inset(4), 10, 9, 4, .35f);
            gfx::fillRound(c.inset(4), 10, th.dark ? 0x2E3137 : 0xFFFFFF);
        }
        if (auto img = iconGet(it.id); img && img->w) gfx::image(it.id, ic, a, e < 1 ? ICON : grow > 0 ? ICON * 1.12f : 0);
        else if (img) { // no icon at all: first letter on a coloured square
            gfx::fillRound(ic, ic.w() * .22f, w->color, a);
            if (ic.w() > 30) gfx::text(it.name.substr(0, 1), ic, {ic.w() * .46f, 600, Align::Center, 1}, on, a, true);
        } else gfx::fillRound(ic, ic.w() * .22f, th.dark ? 0xFFFFFF : 0x000000, .07f * a);
        float la = smooth(.6f, 1, e) * (match(it) ? 1.f : .25f);
        if (la > 0) gfx::text(it.name, rectWH(c.l + 5, end.b + 7, CW - 10, 32), {12, 400, Align::Center, 2}, th.text, la);
        if (removing && e >= 1 && !lifted) { // red sign on every icon
            float X = end.r + 3, Y = end.t - 1;
            gfx::fillCircle(X, Y, 9, 0xD0394A);
            gfx::line(X - 3.2f, Y - 3.2f, X + 3.2f, Y + 3.2f, 0xFFFFFF, 1, 1.7f);
            gfx::line(X - 3.2f, Y + 3.2f, X + 3.2f, Y - 3.2f, 0xFFFFFF, 1, 1.7f);
        }
    }
    gfx::unclip();
    if (e >= 1 && rows > vis) { // scroll bar
        float H = pl.h() - 12, k = H * vis / rows, y = pl.t + 6 + (H - k) * (maxScroll() > 0 ? scroll / maxScroll() : 0);
        gfx::fillRound(rectWH(pl.r - 7, y, 3.5f, k), 1.75f, th.dark ? 0xFFFFFF : 0x000000, .28f);
    }
    if (e >= 1 && bar()) {
        RectF b = barBox();
        std::wstring name, msg = L"Click an icon to remove it";
        if (canUndoRemove(id, &name)) msg = L"\x201C" + name + L"\x201D removed";
        gfx::shadow(b, 9, 8, 2, .35f);
        gfx::fillRound(b, 9, 0x101215);
        gfx::strokeRound(b, 9, 0xFFFFFF, .16f);
        float r = b.r - 8;
        for (auto& q : btns) if (q.id == B_UNDO || q.id == B_DONE) {
            gfx::fillRound(q.r, 6, 0xFFFFFF, btn == q.id ? .26f : .14f);
            gfx::text(q.id == B_UNDO ? L"Undo" : L"Done", q.r, {12.5f, 600, Align::Center, 1}, 0xFFFFFF, 1, true);
            r = std::min(r, q.r.l - 6);
        }
        gfx::text(msg, {b.l + 12, b.t, r, b.b}, {12.5f, 400, Align::Left, 1}, 0xFFFFFF, 1, true);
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
        if (t >= 1 && dir > 0) layout(); // the window no longer has to cover the tile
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
            float want = (int)i == hover && !drag && !closing ? 1.f : 0.f; // the icon under the mouse pops out
            auto g = pop.find(iid);
            if (want > 0 || g != pop.end()) {
                float& v = pop[iid];
                v = fabsf(want - v) < .04f ? want : v + (want - v) * std::min(1.f, dt * 20);
                if (v != want) busy = true;
                if (v == 0) pop.erase(iid);
            }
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
    if (edit) endRename(true);
    closing = true; dir = -1; pinned = false; removing = false; find.clear();
    if (drag) { drag = false; at.clear(); }
    down = -1; hover = -1; btn = 0; sel = -1; edge = 0; moving = false;
    scrollTo = scroll = 0;
    tip.kill();
    if (now) t = 0;
    layout(); // the window covers the tile again, to shrink back into it
    draw();
    animate();
}
void Panel::open(int i, bool admin) {
    auto w = this->w();
    if (!w || i < 0 || i >= count()) return;
    std::wstring wid = id, iid = w->items[i].id;
    if (g_settings.closeAfter && !pinned) close();
    startItem(wid, iid, admin);
}
void Panel::ensureVisible(int i) {
    float y = (i / cols) * CH;
    if (y < scrollTo) scrollTo = y;
    if (y + CH > scrollTo + vis * CH) scrollTo = y + CH - vis * CH;
    animate();
}

// ---- changing the name in place ------------------------------------------
static LRESULT CALLBACK nameProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
    auto p = (Panel*)ref;
    if (m == WM_KEYDOWN && (wp == VK_RETURN || wp == VK_ESCAPE)) { PostMessageW(p->h, WM_APP + 60, wp == VK_RETURN, 0); return 0; }
    if (m == WM_CHAR && (wp == L'\r' || wp == 27)) return 0;
    if (m == WM_KILLFOCUS) PostMessageW(p->h, WM_APP + 60, 1, 1);
    return DefSubclassProc(h, m, wp, lp);
}
void Panel::rename() {
    auto w = this->w();
    if (!w || edit) return;
    tip.set(h, L"", s);
    find.clear();
    RectF b = titleBox();
    int hgt = (int)std::lround(26 * s);
    edit = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"EDIT", w->name.c_str(), WS_POPUP | ES_AUTOHSCROLL, win.left + (int)((b.l - 4) * s), win.top + (int)(b.cy() * s) - hgt / 2,
        (int)((b.w() + 2) * s), hgt, h, nullptr, g_inst, nullptr);
    if (!edit) return;
    if (!font) font = CreateFontW(-(int)std::lround(16 * s), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    SendMessageW(edit, WM_SETFONT, (WPARAM)font, FALSE);
    SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN, (LPARAM)std::lround(4 * s));
    SendMessageW(edit, EM_SETLIMITTEXT, 80, 0);
    SetWindowSubclass(edit, nameProc, 1, (DWORD_PTR)this);
    hold = true;
    ShowWindow(edit, SW_SHOW);
    SetFocus(edit);
    SendMessageW(edit, EM_SETSEL, 0, -1);
    hold = false;
    draw();
}
void Panel::endRename(bool keep) {
    if (!edit) return;
    HWND e = edit;
    std::wstring n(GetWindowTextLengthW(e), 0);
    GetWindowTextW(e, n.data(), (int)n.size() + 1);
    edit = nullptr;
    RemoveWindowSubclass(e, nameProc, 1);
    while (!n.empty() && iswspace(n.back())) n.pop_back();
    while (!n.empty() && iswspace(n.front())) n.erase(n.begin());
    auto w = this->w();
    if (keep && w && !n.empty() && n != w->name) { w->name = n; saveStore(); }
    bool mine = GetForegroundWindow() == e;
    hold = true;
    DestroyWindow(e);
    if (mine) { SetForegroundWindow(h); SetFocus(h); }
    hold = false;
    tip.set(h, L"", s);
    if (!closing) { refreshWallet(id); lookChangedOutside(); if (!mine && !pinned && GetForegroundWindow() != h) close(); }
}
void Panel::typed(wchar_t c) { // type to find a program
    if (c == 8) { if (!find.empty()) find.pop_back(); }
    else if (c >= 32 && find.size() < 40 && !(c == ' ' && find.empty())) find += c;
    else return;
    tip.set(h, L"", s);
    auto w = this->w();
    sel = -1;
    if (w && !find.empty()) {
        for (int i = 0; i < count() && sel < 0; ++i) if (!StrCmpNIW(w->items[i].name.c_str(), find.c_str(), (int)find.size())) sel = i;
        for (int i = 0; i < count() && sel < 0; ++i) if (match(w->items[i])) sel = i;
        if (sel >= 0) ensureVisible(sel);
    }
    draw();
}

// ---- moving the open wallet, or making it larger -------------------------
void Panel::adjust(POINT c) {
    auto w = this->w();
    if (!w) return;
    float dx = (float)(c.x - from.x), dy = (float)(c.y - from.y);
    own = true;
    if (moving) { ox = was.l + dx; oy = was.t + dy; layout(); draw(); return; }
    RectF r = was;
    if (edge & 1) r.l += dx;
    if (edge & 2) r.r += dx;
    if (edge & 4) r.t += dy;
    if (edge & 8) r.b += dy;
    int c0 = cols, v0 = vis;
    if (edge & 3) w->openCols = (int)clampf(std::round((r.w() / s - 2 * (SIDE + PADIN)) / CW), 1, 14);
    if (edge & 12) w->openRows = (int)clampf(std::round((r.h() / s - panelHead() - SIDE - 2 * PADIN - foot()) / CH), 1, 14);
    ox = was.l; oy = was.t;
    layout();
    if (edge & 1) ox = was.r - P.w() * s;
    if (edge & 4) oy = was.b - P.h() * s;
    if (edge & 5) layout();
    if (c0 != cols || v0 != vis) draw();
}

void Panel::command(int b) {
    auto w = this->w();
    if (!w) return;
    auto below = [&](int id) { POINT q{}; for (auto& k : btns) if (k.id == id) q = {win.left + (int)(k.r.l * s), win.top + (int)((k.r.b + 3) * s)}; return q; };
    switch (b) {
    case B_CLOSE: close(); break;
    case B_PIN: pinned = !pinned; buttons(); draw(); break;
    case B_TITLE: case B_RENAME: rename(); break;
    case B_PROGRAMS: case B_BIG: pickPrograms(w); break;
    case B_FOLDER: pickPrograms(w, true); break;
    case B_LOOK: editLook(id); break;
    case B_FILE: addFiles(w, false, nullptr); break;
    case B_ALL: startAll(w); break;
    case B_REMOVE: removing = !removing; keepCols = cols; keepVis = vis; own = true; layout(); draw(); break;
    case B_DONE: removing = false; layout(); draw(); break;
    case B_UNDO: undoRemove(id); break;
    case B_MENU: showWalletMenu(w, below(B_MENU), h); break;
    case B_SORT: showSortMenu(w, below(B_SORT), h); break;
    }
}

static LPCWSTR cursorFor(int e) {
    if (e == 5 || e == 10) return IDC_SIZENWSE;
    if (e == 6 || e == 9) return IDC_SIZENESW;
    return e & 3 ? IDC_SIZEWE : e & 12 ? IDC_SIZENS : IDC_ARROW;
}
static LRESULT CALLBACK panelProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto p = (Panel*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!p) return DefWindowProcW(h, m, wp, lp);
    float x = GET_X_LPARAM(lp) / p->s, y = GET_Y_LPARAM(lp) / p->s;
    if (p->closing && m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) return 0;
    DWORD mp = GetMessagePos();
    POINT here{GET_X_LPARAM(mp), GET_Y_LPARAM(mp)};
    switch (m) {
    case WM_APP + 60: if (p->edit) p->endRename(wp != 0); return 0;
    case WM_TIMER:
        if (wp == 2) { KillTimer(h, 2); if (!p->closing) { p->layout(); p->draw(); } } else p->tick();
        return 0;
    case WM_DPICHANGED: return 0;
    case WM_SETCURSOR: {
        int e = p->edge ? p->edge : p->moving || p->drag || p->t < 1 ? 0 : p->edgeAt((here.x - p->win.left) / p->s, (here.y - p->win.top) / p->s);
        SetCursor(LoadCursorW(nullptr, cursorFor(e)));
        return TRUE;
    }
    case WM_CLOSE:
        if (!p->closing) { p->close(); return 0; }
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
        RevokeDragDrop(h);
        DestroyWindow(h);
        for (size_t i = 0; i < panels.size(); ++i) if (panels[i].get() == p) { panels.erase(panels.begin() + i); break; }
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && !hold && !p->pinned && !(p->edit && (HWND)lp == p->edit)) p->close();
        return 0;
    case WM_CTLCOLOREDIT: { // the name field looks like the title it stands in for
        auto w = p->w();
        uint32_t c = w ? mix(w->color, 0x000000, .28f) : 0, o = onColor(c);
        auto cr = [](uint32_t v) { return RGB(v >> 16 & 255, v >> 8 & 255, v & 255); };
        SetTextColor((HDC)wp, cr(o)); SetBkColor((HDC)wp, cr(c));
        if (p->brush) DeleteObject(p->brush);
        p->brush = CreateSolidBrush(cr(c));
        return (LRESULT)p->brush;
    }
    case WM_MOUSEMOVE:
        if (!p->track) { TRACKMOUSEEVENT e{sizeof e, TME_LEAVE, h, 0}; p->track = TrackMouseEvent(&e); }
        p->mx = x; p->my = y;
        if (p->t < 1) return 0;
        if (p->edge || p->moving) { p->adjust(here); return 0; }
        if (p->btnDown == B_TITLE && (abs(here.x - p->from.x) > 5 || abs(here.y - p->from.y) > 5)) { p->moving = true; p->btnDown = 0; p->tip.set(h, L"", p->s); p->adjust(here); return 0; }
        if (p->down >= 0 && !p->drag && !p->removing && p->find.empty() && (fabsf(x - p->px0) > 6 || fabsf(y - p->py0) > 6) && p->count() > 1) {
            p->drag = true;
            p->order.clear(); p->at.clear();
            auto w = p->w();
            for (int i = 0; i < p->count(); ++i) { RectF c = p->cell(i); p->order.push_back(w->items[i].id); p->at[w->items[i].id] = {c.l, c.t}; }
            RectF c = p->cell(p->down);
            p->gx = p->px0 - c.l; p->gy = p->py0 + p->scroll - c.t;
            p->hover = -1; p->tip.set(h, L"", p->s);
        }
        if (p->drag) { p->updateOrder(); p->animate(); p->draw(); }
        else p->hotspot(x, y);
        return 0;
    case WM_MOUSELEAVE: p->track = false; if (p->hover >= 0 || p->btn) { p->hover = -1; p->btn = 0; p->animate(); p->draw(); } return 0;
    case WM_LBUTTONDOWN: {
        if (p->edit) p->endRename(true);
        if (!p->P.inset(-5).has(x, y)) { if (!p->pinned) p->close(); return 0; }
        if (p->t < 1) return 0;
        p->from = here;
        p->was = {p->ox, p->oy, p->ox + p->P.w() * p->s, p->oy + p->P.h() * p->s};
        p->hotspot(x, y);
        p->sel = -1; p->px0 = x; p->py0 = y;
        SetCapture(h);
        if ((p->edge = p->edgeAt(x, y))) return 0;
        // the empty part of the title and the ribbon moves the window as well
        p->btnDown = !p->btn && p->hover < 0 && y < p->P.t + panelHead() ? B_TITLE : p->btn;
        p->down = p->hover;
        p->draw();
        return 0;
    }
    case WM_LBUTTONUP: {
        int d = p->down, b = p->btnDown;
        bool dr = p->drag, adjusted = p->edge || p->moving, sized = p->edge != 0;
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
        p->down = -1; p->btnDown = 0; p->edge = 0; p->moving = false;
        ReleaseCapture();
        if (adjusted) { if (sized) saveStore(); p->hotspot(x, y); p->draw(); return 0; }
        if (dr) { p->animate(); if (w) { refreshWallet(w->id); lookChangedOutside(); } p->hotspot(x, y); return 0; }
        p->draw();
        if (d >= 0 && p->hit(x, y) == d && w) {
            if (p->removing) { removeItem(w, w->items[d].id); return 0; }
            p->open(d, false);
            return 0;
        }
        if (b) for (auto& q : p->btns) if (q.id == b && q.r.has(x, y)) { p->command(b); return 0; }
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (p->drag) { p->drag = false; p->animate(); }
        p->down = -1; p->btnDown = 0; p->edge = 0; p->moving = false;
        return 0;
    case WM_RBUTTONUP: {
        if (!p->P.has(x, y)) { if (!p->pinned) p->close(); return 0; }
        int i = p->hit(x, y);
        POINT c; GetCursorPos(&c);
        auto w = p->w();
        if (!w) return 0;
        if (i >= 0) showItemMenu(w, w->items[i].id, c, h); else showWalletMenu(w, c, h);
        return 0;
    }
    case WM_MOUSEWHEEL: {
        float d = GET_WHEEL_DELTA_WPARAM(wp) / 120.f;
        auto w = p->w();
        if (GetKeyState(VK_CONTROL) < 0 && w) { // Ctrl and the wheel: icon size, as in File Explorer
            w->openIcon = clampf(w->openIcon + (d > 0 ? 8.f : -8.f), 32, 96);
            p->layout(); p->draw();
            SetTimer(g_main, 6, 800, nullptr); // saved a moment later
            return 0;
        }
        p->scrollTo = clampf(p->scrollTo - d * p->CH * .9f, 0, p->maxScroll());
        p->hover = -1;
        p->animate();
        return 0;
    }
    case WM_KEYDOWN: {
        int n = p->count();
        auto w = p->w();
        if (wp == VK_ESCAPE) {
            if (!p->find.empty()) { p->find.clear(); p->sel = -1; p->draw(); }
            else if (p->removing) p->command(B_DONE);
            else p->close();
            return 0;
        }
        if (wp == 'Z' && GetKeyState(VK_CONTROL) < 0) { if (canUndoRemove(p->id)) undoRemove(p->id); return 0; }
        if (!n || !w) { if (wp == VK_RETURN && w) pickPrograms(w); return 0; }
        int o = p->sel;
        switch (wp) {
        case VK_RIGHT: case VK_TAB: p->sel = o < 0 ? 0 : (o + 1) % n; break;
        case VK_LEFT: p->sel = o < 0 ? n - 1 : (o + n - 1) % n; break;
        case VK_DOWN: p->sel = o < 0 ? 0 : std::min(n - 1, o + p->cols); break;
        case VK_UP: p->sel = o < 0 ? 0 : std::max(0, o - p->cols); break;
        case VK_HOME: p->sel = 0; break;
        case VK_END: p->sel = n - 1; break;
        case VK_RETURN: if (o >= 0) p->open(o, false); return 0;
        case VK_DELETE: if (o >= 0) { removeItem(w, w->items[o].id); } return 0;
        case VK_F2: if (o >= 0) renameItem(w, w->items[o].id); else p->rename(); return 0;
        case VK_APPS: if (o >= 0) { RectF c = p->cell(o); showItemMenu(w, w->items[o].id, {p->win.left + (int)(c.cx() * p->s), p->win.top + (int)((c.cy() - p->scroll) * p->s)}, h); } return 0;
        default: return 0;
        }
        p->ensureVisible(p->sel);
        p->draw();
        return 0;
    }
    case WM_CHAR: p->typed((wchar_t)wp); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

void openWallet(const std::wstring& id) {
    auto w = findWallet(id);
    if (!w) return;
    if (auto p = panelOf(id)) { SetForegroundWindow(p->h); return; }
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
void panelRemoved(const std::wstring& id) { if (auto p = panelOf(id)) { p->undoTill = GetTickCount64() + 7000; SetTimer(p->h, 2, 7100, nullptr); } }
void panelRefresh(const std::wstring& id) {
    auto p = panelOf(id);
    if (!p) return;
    if (!p->w()) { p->pinned = false; p->close(true); return; }
    if (!p->drag) {
        p->layout();
        p->sel = std::min(p->sel, p->count() - 1);
        p->hover = -1;
    }
    p->draw();
}
