// The closed wallets that sit on the desktop
#include "common.h"

// A tile is drawn in a window with some room around it for the shadow and the name.
// Its "slot" is the space it takes on the desktop, name included. Slots never overlap.
static const float PADX = 22, PADT = 14, GAP = 5, LABELH = 33, SIDEGAP = 6, TOPGAP = 4, MINSIZE = 40;

// ---- sizes in desktop icons ----------------------------------------------
static SIZE cellPx{};            // the desktop's icon spacing, pixels
static float cellScale = 1;
static HWND desktopList() {
    HWND top = GetShellWindow(), v = top ? FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr) : nullptr;
    for (HWND w = nullptr; !v && (w = FindWindowExW(nullptr, w, L"WorkerW", nullptr));) v = FindWindowExW(w, nullptr, L"SHELLDLL_DefView", nullptr);
    return v ? FindWindowExW(v, nullptr, L"SysListView32", nullptr) : nullptr;
}
SIZE iconSpacing() { return cellPx; }
bool refreshCell() {
    float s = scaleOf(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY));
    SIZE c{};
    DWORD_PTR r = 0;
    if (HWND l = desktopList()) if (SendMessageTimeoutW(l, LVM_GETITEMSPACING, FALSE, 0, SMTO_ABORTIFHUNG, 250, &r)) c = {LOWORD(r), HIWORD(r)};
    if (c.cx < 40 * s || c.cx > 400 * s || c.cy < 50 * s || c.cy > 500 * s) {
        if (cellPx.cx && s == cellScale) return false; // Explorer is busy: keep what we know
        c = {(LONG)std::lround(76 * s), (LONG)std::lround(101 * s)};
    }
    bool ch = c.cx != cellPx.cx || c.cy != cellPx.cy || s != cellScale;
    cellPx = c; cellScale = s;
    return ch;
}
SizeF2 cellSize(int cx, int cy) {
    if (!cellPx.cx) refreshCell();
    float cw = cellPx.cx / cellScale, ch = cellPx.cy / cellScale, foot = TOPGAP + GAP + LABELH;
    float side = std::max(MINSIZE, std::min(cw - 2 * SIDEGAP, ch - foot)); // one icon: a square that fits its place
    return {std::floor(cx <= 1 ? side : cx * cw - 2 * SIDEGAP), std::floor(cy <= 1 ? side : side + (cy - 1) * ch)};
}
SizeF2 bodySize(const Look& w) { return w.cellsX > 0 && w.cellsY > 0 ? cellSize(w.cellsX, w.cellsY) : SizeF2{w.w, w.h}; }

struct Tile {
    std::wstring id;
    HWND h = nullptr;
    Surface surf;
    float s = 1;             // screen scale (1.25 = 125 %)
    HMONITOR mon = nullptr;
    float x = 0, y = 0;      // corner of the wallet itself (not of its window), pixels
    float hover = 0, hoverTo = 0;
    bool hot = false, down = false, drag = false, open = false, track = false;
    int edge = 0;            // being resized by: 1 left, 2 right, 4 top, 8 bottom
    POINT start{};
    float gx = 0, gy = 0;    // where the wallet was taken hold of
    RectF from{};            // its rectangle when resizing began
    int over = -1, pressed = -1;    // icon under the mouse, icon being clicked
    std::vector<float> pop;  // how away each icon has popped out, 0 to 1
    Tip tip;
    std::vector<RectF> icons;       // the desktop's icons, read when moving or resizing begins
    WalletPtr w() const { return findWallet(id); }
    SizeF2 size() const { auto p = w(); return p ? bodySize(*p) : SizeF2{92, 92}; }
    RectF body() const { auto z = size(); return rectWH(PADX, PADT, z.w, z.h); }
    RectF bodyPx() const { auto z = size(); return rectWH(x, y, z.w * s, z.h * s); }
    float foot() const { auto p = w(); return !p || p->showName ? GAP + LABELH : TOPGAP; }
    RectF slotOf(const RectF& b) const { return {b.l - SIDEGAP * s, b.t - TOPGAP * s, b.r + SIDEGAP * s, b.b + foot() * s}; }
    RectF slot() const { return slotOf(bodyPx()); }
    POINT pos() const { return {(int)std::lround(x - PADX * s), (int)std::lround(y - PADT * s)}; }
    SIZE px() const { auto z = size(); return {(int)ceilf((z.w + 2 * PADX) * s), (int)ceilf((PADT + z.h + GAP + LABELH + 4) * s)}; }
    std::vector<RectF> slots() const { auto p = w(); return p ? previewSlots(*p, (int)p->items.size(), body()) : std::vector<RectF>{}; }
    bool direct() const { auto p = w(); return p && clickStarts(*p, slots(), body()); }
    int iconAt(POINT c) const;
    void hoverAt(POINT c);
    void draw();
};
static std::vector<std::unique_ptr<Tile>> tiles;
static Tile* tileOf(const std::wstring& id) { for (auto& t : tiles) if (t->id == id) return t.get(); return nullptr; }

float scaleOf(HMONITOR m) {
    typedef HRESULT(WINAPI * F)(HMONITOR, int, UINT*, UINT*);
    static F f = (F)(void*)GetProcAddress(LoadLibraryW(L"shcore.dll"), "GetDpiForMonitor");
    UINT x = 96, y = 96;
    if (f && SUCCEEDED(f(m, 0, &x, &y)) && x) return x / 96.f;
    HDC dc = GetDC(nullptr);
    x = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return x / 96.f;
}

// ---- the wallet shape, shared by the tile (e = 0) and the open panel (e = 1) ----
static float outlineOf(const Look& w, const RectF& t) { return std::min(w.outline, std::min(t.w(), t.h()) * .3f); }
float panelSide(const Look& w) { return clampf(w.outline, 0, 12); }
std::vector<RectF> previewSlots(const Look& w, int n, const RectF& t) {
    std::vector<RectF> r;
    if (n <= 0) return r;
    float m = std::min(t.w(), t.h()), o = outlineOf(w, t);
    RectF p = t.inset(o);
    float pad = std::max(clampf(m * .075f, 3, 12), (m / 2 * w.corner - o) * .29f), gap = clampf(m * .06f, 2.5f, 11);
    float W = std::max(8.f, p.w() - 2 * pad), H = std::max(8.f, p.h() - 2 * pad);
    float low = m < 70 ? 14.f : 16.f, best = 0;
    int cols = 1;
    auto fit = [&](int c, int k) { int rw = (k + c - 1) / c; return std::min((W - (c - 1) * gap) / c, (H - (rw - 1) * gap) / rw); };
    for (int c = 1; c <= n; ++c) if (float z = fit(c, n); z > best + .01f) { best = z; cols = c; }
    if (best < low) { // too many to show them all: as many as stay readable
        cols = std::max(1, (int)((W + gap) / (low + gap)));
        n = std::min(n, cols * std::max(1, (int)((H + gap) / (low + gap))));
        best = fit(cols, n);
    }
    int rows = (n + cols - 1) / cols;
    best = std::min({best, rows == 1 || cols == 1 ? m * .58f : m * .40f, 72.f});
    auto spread = [&](float room, int k) { return k > 1 ? clampf((room - k * best) / (k - 1 + .6f), gap, std::max(gap, best * .45f)) : gap; }; // use the space there is
    float gx = spread(W, cols), gy = spread(H, rows);
    float x0 = p.cx() - (cols * best + (cols - 1) * gx) / 2, y0 = p.cy() - (rows * best + (rows - 1) * gy) / 2;
    for (int i = 0; i < n; ++i) r.push_back(rectWH(x0 + (i % cols) * (best + gx), y0 + (i / cols) * (best + gy), best, best));
    return r;
}
// Icons that are big enough to hit work like a dock: they pop out under the mouse and one click starts them.
bool clickStarts(const Look& w, const std::vector<RectF>& sl, const RectF& b) {
    if (sl.empty() || w.click == 2) return false;
    return w.click == 1 || (sl[0].w() >= 22 && std::max(b.w(), b.h()) >= 100);
}
float panelHead() { return g_settings.ribbon ? 96.f : 48.f; }
void drawWalletShape(const Look& w, const RectF& f, float e, const RectF& tile, float hover, bool hot, RectF* plateOut) {
    Theme t = themeOf(w);
    float m = std::min(tile.w(), tile.h()), o = outlineOf(w, tile), r0 = m / 2 * w.corner;
    float side = lerp(o, panelSide(w), e), r = lerp(r0, 18, e);
    float solid = 1 - w.clear;
    float ba = lerp(solid, 1, e);                                        // the open wallet is solid, so its names stay readable
    float oa = lerp(w.clearOutline ? solid : 1, 1, e);
    if (hover > 0 || hot) { ba = std::min(1.f, ba + .10f * hover + (hot ? .25f : 0)); oa = std::min(1.f, oa + .15f * hover + (hot ? .5f : 0)); }
    uint32_t top = mix(w.color, 0xFFFFFF, .13f + .10f * hover), bot = mix(w.color, 0x000000, .05f);
    if (hot) { top = mix(w.color, 0xFFFFFF, .42f); bot = mix(w.color, 0xFFFFFF, .25f); }
    RectF p{f.l + side, f.t + lerp(o, panelHead(), e), f.r - side, f.b - side};
    float pr = std::max(e > .5f ? 6.f : 0.f, r - side);

    gfx::shadow(f, r, lerp(5, 18, e), lerp(2, 8, e), lerp(.36f, .42f, e) * std::max(ba, side > .3f ? oa * .7f : 0.f));
    if (ba < .02f) gfx::fillRound(f, r, 0x808080, .006f);                 // invisible, but still takes the click
    uint32_t pc = hover > 0 && e == 0 ? mix(t.plate, t.dark ? 0xFFFFFF : w.color, .05f * hover) : t.plate;
    gfx::fillRound(p.inset(side > .3f || e > 0 ? -.5f : 0), pr + .5f, pc, ba); // half a unit under the outline, so no gap shows
    if (side > .3f || e > 0) {
        gfx::ring(f, r, p, pr, top, bot, oa);
        if (side >= 2) gfx::strokeRound(f, r, 0xFFFFFF, .16f * oa, 1);
    }
    if (plateOut) *plateOut = p;
}

RectF tileLabel(const RectF& t) { return {t.l - SIDEGAP, t.b + GAP, t.r + SIDEGAP, t.b + GAP + LABELH}; }
void Tile::draw() {
    auto w = this->w();
    if (!w || !h) return;
    SIZE z = px();
    surf.ensure(z.cx, z.cy);
    gfx::begin(surf, s);
    RectF b = body();
    if (!open) {
        // Windows passes clicks through fully transparent pixels. This invisible square (1/255) lets the
        // mouse take hold of the round corners and the edges as well.
        gfx::fillRound(b.inset(-5), 0, 0x808080, .006f);
        drawWalletShape(*w, b, 0, b, hover, hot, nullptr);
        Theme t = themeOf(*w);
        uint32_t sign = t.dark ? mix(w->color, 0xFFFFFF, .45f) : w->color;
        if (w->items.empty()) {
            float k = std::min(b.w(), b.h()) * .11f;
            gfx::line(b.cx() - k, b.cy(), b.cx() + k, b.cy(), sign, 1, 2.4f);
            gfx::line(b.cx(), b.cy() - k, b.cx(), b.cy() + k, sign, 1, 2.4f);
        }
        auto sl = slots();
        bool act = clickStarts(*w, sl, b);
        int n = (int)w->items.size(), more = act && n > (int)sl.size() ? n - (int)sl.size() + 1 : 0; // the last place says how many are left
        pop.resize(sl.size(), 0);
        std::vector<int> seq;
        for (int i = 0; i < (int)sl.size(); ++i) seq.push_back(i);
        std::stable_sort(seq.begin(), seq.end(), [&](int x, int y) { return pop[x] < pop[y]; }); // the biggest is drawn on top
        for (int i : seq) {
            RectF c = sl[i];
            const Item& it = w->items[i];
            float k = c.w() * (.135f * pop[i] - (pressed == i && over == i ? .07f : 0));
            c = c.inset(-k);
            if (more && i == (int)sl.size() - 1) {
                gfx::fillRound(c, c.w() * .26f, t.dark ? 0xFFFFFF : 0x000000, .10f + .08f * pop[i]);
                gfx::text(L"+" + std::to_wstring(more), c, {std::max(9.f, c.w() * .36f), 600, Align::Center, 1}, t.text, 1, true);
                continue;
            }
            if (pop[i] > .5f) gfx::fillRound(c.inset(-c.w() * .07f), c.w() * .24f, t.dark ? 0xFFFFFF : 0x000000, .12f * (pop[i] - .5f) * 2);
            auto img = iconGet(it.id);
            if (img && img->w) gfx::image(it.id, c, 1, pop[i] > 0 ? sl[i].w() * 1.27f : 0);
            else if (img) { // no icon: first letter of the name
                gfx::fillRound(c, c.w() * .25f, w->color);
                gfx::text(it.name.substr(0, 1), c, {c.w() * .56f, 600, Align::Center, 1}, onColor(w->color), 1, true);
            } else gfx::fillRound(c, c.w() * .25f, t.dark ? 0xFFFFFF : 0x000000, .08f);
        }
        if (w->showName) {
            // an invisible backing (1/255) makes the whole name clickable, not only its letters
            gfx::fillRound(tileLabel(b), 0, 0x808080, .006f);
            gfx::textHalo(w->name, tileLabel(b), {12, 400, Align::Center, 2});
        }
    }
    gfx::end();
    gfx::present(h, surf, pos());
}

int Tile::iconAt(POINT c) const {
    auto sl = slots();
    float x = (c.x - this->x) / s + PADX, y = (c.y - this->y) / s + PADT;
    float g = 3; // up to half the space between two icons
    if (sl.size() > 1) g = clampf((std::max(sl[1].l - sl[0].r, sl[1].t - sl[0].b)) / 2, 2, 9);
    for (int i = 0; i < (int)sl.size(); ++i) if (sl[i].inset(-g).has(x, y)) return i;
    return -1;
}
void Tile::hoverAt(POINT c) {
    auto w = this->w();
    if (!w) return;
    int o = !drag && !edge && direct() ? iconAt(c) : -1;
    if (o != over) { over = o; SetTimer(h, 1, 15, nullptr); }
    int n = (int)w->items.size(), shown = (int)slots().size();
    bool rest = o == shown - 1 && n > shown;
    tip.set(h, drag || edge || !direct() ? L"" : o >= 0 && !rest ? w->items[o].name : L"Open \x201C" + w->name + L"\x201D", s);
}

// ---- where the tile is ---------------------------------------------------
static MONITORINFOEXW info(HMONITOR m) { MONITORINFOEXW i{}; i.cbSize = sizeof i; GetMonitorInfoW(m, &i); return i; }
static RectF areaOf(HMONITOR m) { RECT a = info(m).rcWork; return {(float)a.left, (float)a.top, (float)a.right, (float)a.bottom}; }
struct FindMon { std::wstring name; HMONITOR m = nullptr; };
static HMONITOR monitorNamed(const std::wstring& n) {
    FindMon f{n};
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
        auto f = (FindMon*)p;
        if (f->name == info(m).szDevice) { f->m = m; return FALSE; }
        return TRUE;
    }, (LPARAM)&f);
    return f.m ? f.m : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
}
static void place(Tile& t) { // saved position -> pixels, always inside the screen
    auto w = t.w();
    if (!w) return;
    t.mon = monitorNamed(w->monitor);
    t.s = scaleOf(t.mon);
    RectF a = areaOf(t.mon), b = t.bodyPx();
    t.x = w->fromRight ? a.r - (float)w->dx * t.s - b.w() : a.l + (float)w->dx * t.s;
    t.y = w->fromBottom ? a.b - (float)w->dy * t.s - b.h() : a.t + (float)w->dy * t.s;
}
static void remember(Tile& t) { // pixels -> saved position
    auto w = t.w();
    if (!w) return;
    RectF a = areaOf(t.mon), b = t.bodyPx();
    float l = b.l - a.l, r = a.r - b.r, u = b.t - a.t, d = a.b - b.b;
    w->monitor = info(t.mon).szDevice;
    w->fromRight = r < l; w->dx = (w->fromRight ? r : l) / t.s;
    w->fromBottom = d < u; w->dy = (w->fromBottom ? d : u) / t.s;
    w->placed = true;
}

// ---- keeping wallets apart -----------------------------------------------
static bool hits(const RectF& a, const RectF& b) { return a.l < b.r - .5f && b.l < a.r - .5f && a.t < b.b - .5f && b.t < a.b - .5f; }
static std::vector<RectF> othersOn(const Tile& t) {
    std::vector<RectF> v;
    for (auto& o : tiles) if (o.get() != &t && o->mon == t.mon) v.push_back(o->slot());
    return v;
}
// Moves r to the closest place on the screen where it touches none of the taken places. False when the screen is full.
static bool nearestFree(RectF& r, const std::vector<RectF>& taken, const RectF& a) {
    float w = r.w(), h = r.h();
    float x = clampf(r.l, a.l, std::max(a.l, a.r - w)), y = clampf(r.t, a.t, std::max(a.t, a.b - h));
    auto ok = [&](float X, float Y) {
        if (X < a.l - .5f || Y < a.t - .5f || (X + w > a.r + .5f && X > a.l + .5f) || (Y + h > a.b + .5f && Y > a.t + .5f)) return false;
        for (auto& o : taken) if (hits(rectWH(X, Y, w, h), o)) return false;
        return true;
    };
    std::vector<float> xs{x, a.l, a.r - w}, ys{y, a.t, a.b - h}; // the closest free place always touches something
    for (auto& o : taken) { xs.push_back(o.l - w); xs.push_back(o.r); ys.push_back(o.t - h); ys.push_back(o.b); }
    float best = 1e18f, bx = 0, by = 0;
    for (float X : xs) for (float Y : ys) {
        float d = (X - x) * (X - x) + (Y - y) * (Y - y);
        if (d < best && ok(X, Y)) { best = d; bx = X; by = Y; }
    }
    if (best > 1e17f) { r = rectWH(x, y, w, h); return false; }
    r = rectWH(bx, by, w, h);
    return true;
}
static void moveSlot(Tile& t, const RectF& s) { t.x = s.l + SIDEGAP * t.s; t.y = s.t + TOPGAP * t.s; }
static void keepApart(const std::wstring& first) {
    std::vector<Tile*> order;
    if (auto f = tileOf(first)) order.push_back(f);
    for (auto& t : tiles) if (t->id != first) order.push_back(t.get());
    std::map<HMONITOR, std::vector<RectF>> taken;
    for (auto t : order) {
        RectF s = t->slot();
        nearestFree(s, taken[t->mon], areaOf(t->mon));
        moveSlot(*t, s);
        taken[t->mon].push_back(s);
    }
}
void layoutTiles(const std::wstring& first, bool save) {
    for (auto& t : tiles) if (!t->drag && !t->edge) place(*t);
    keepApart(first);
    if (save) for (auto& t : tiles) if (auto w = t->w(); w && w->monitor == info(t->mon).szDevice) remember(*t);
    for (auto& t : tiles) t->draw();
}
// first free spot: down from the top right corner, then the next column
static void autoPlace(Tile& t, const std::vector<RectF>& taken, HMONITOR mon) {
    t.mon = mon;
    t.s = scaleOf(mon);
    RectF a = areaOf(mon), s = t.slot();
    float w = s.w(), h = s.h(), in = 12 * t.s;
    for (float x = a.r - w - in; x >= a.l; x -= 12 * t.s) for (float y = a.t + in; y + h <= a.b; y += 6 * t.s) {
        RectF r = rectWH(x, y, w, h);
        bool ok = true;
        for (auto& o : taken) if (hits({r.l - in / 2, r.t - in / 2, r.r + in / 2, r.b + in / 2}, o)) { ok = false; break; }
        if (ok) { moveSlot(t, r); remember(t); return; }
    }
    s = rectWH(a.r - w, a.t, w, h);
    nearestFree(s, othersOn(t), a);
    moveSlot(t, s);
    remember(t);
}
static std::vector<RectF> iconPlaces() { // the desktop icons with their names
    std::vector<RectF> v;
    for (auto& r : shellx::desktopIcons()) { float c = (cellPx.cx - r.w()) / 2; v.push_back({r.l - c, r.t - 2, r.r + c, r.t + cellPx.cy - 4}); }
    return v;
}
void lineUpTiles() {
    HMONITOR m = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    auto taken = iconPlaces();
    for (auto& t : tiles) { autoPlace(*t, taken, m); taken.push_back(t->slot()); }
    for (auto& t : tiles) t->draw();
}
RECT tileBodyPx(const std::wstring& id) {
    auto t = tileOf(id);
    if (!t) return {};
    POINT p = t->pos();
    RectF b = t->body();
    return {p.x + (int)std::lround(b.l * t->s), p.y + (int)std::lround(b.t * t->s), p.x + (int)std::lround(b.r * t->s), p.y + (int)std::lround(b.b * t->s)};
}
float tileScale(const std::wstring& id) { auto t = tileOf(id); return t ? t->s : 1; }
HMONITOR tileMonitor(const std::wstring& id) { auto t = tileOf(id); return t ? t->mon : nullptr; }
void setTileOpen(const std::wstring& id, bool open) { if (auto t = tileOf(id)) if (t->open != open) { t->open = open; t->hover = t->hoverTo = 0; t->over = -1; t->pop.assign(t->pop.size(), 0); t->tip.set(t->h, L"", t->s); t->draw(); } }

static bool inFront(const Tile& t) { auto w = t.w(); return walletsInFront() || (w && w->onTop); }
void applyZOrder() {
    for (auto& t : tiles) {
        const UINT f = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING;
        if (inFront(*t)) SetWindowPos(t->h, HWND_TOPMOST, 0, 0, 0, 0, f);
        else {
            if (GetWindowLongW(t->h, GWL_EXSTYLE) & WS_EX_TOPMOST) SetWindowPos(t->h, HWND_NOTOPMOST, 0, 0, 0, 0, f);
            sendToDesktop(t->h);
        }
    }
    raisePanels(); // an open wallet is always in front of the closed ones
}

// ---- lining up with desktop icons and other wallets ------------------------
struct Line { float v; RectF of; };        // a position to line up with, and what is there
struct Lines { std::vector<Line> l, r, cx, t, b, cy; };
static Lines linesFor(const Tile& t) {
    Lines k;
    auto put = [&](const RectF& q) {
        k.l.push_back({q.l, q}); k.r.push_back({q.r, q}); k.cx.push_back({q.cx(), q});
        k.t.push_back({q.t, q}); k.b.push_back({q.b, q}); k.cy.push_back({q.cy(), q});
    };
    for (auto& o : tiles) if (o.get() != &t && o->mon == t.mon) put(o->bodyPx());
    for (auto& q : t.icons) put(q);
    return k;
}
static const Line* closest(const std::vector<Line>& k, float v, float reach, const RectF& me) { // the nearest line; of equal ones, the nearest thing
    const Line* best = nullptr;
    float bd = reach, away = 0;
    for (auto& q : k) {
        float d = fabsf(q.v - v), f = fabsf(q.of.cx() - me.cx()) + fabsf(q.of.cy() - me.cy());
        if (d < bd - .5f || (best && d < bd + .5f && f < away)) { best = &q; bd = std::min(bd, d); away = f; }
    }
    return best;
}
static bool snapping() { return g_settings.snap && GetKeyState(VK_CONTROL) >= 0; } // hold Ctrl to move freely

// thin lines on the desktop that show what a wallet is lined up with
struct Guide { HWND h = nullptr; Surface surf; bool on = false; };
static Guide guides[2];
static void hideGuides() { for (auto& g : guides) if (g.on) { ShowWindow(g.h, SW_HIDE); g.on = false; } }
static void guide(int k, bool vertical, float v, const RectF& a, const RectF& b, float s) {
    auto& g = guides[k];
    if (!g.h) g.h = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST, L"AppWalletGuide", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, g_inst, nullptr);
    float ex = 14 * s, th = std::max(2.f, std::round(1.6f * s));
    float from = vertical ? std::min(a.t, b.t) - ex : std::min(a.l, b.l) - ex, to = vertical ? std::max(a.b, b.b) + ex : std::max(a.r, b.r) + ex;
    int len = std::max(4, (int)(to - from)), w = (int)th;
    g.surf.ensure(vertical ? w : len, vertical ? len : w);
    gfx::begin(g.surf, 1);
    gfx::clear(0xFF3D8B, 1);
    gfx::end();
    gfx::present(g.h, g.surf, vertical ? POINT{(LONG)std::lround(v - th / 2), (LONG)from} : POINT{(LONG)from, (LONG)std::lround(v - th / 2)});
    if (!g.on) { ShowWindow(g.h, SW_SHOWNOACTIVATE); g.on = true; }
}
static void noGuide(int k) { if (guides[k].on) { ShowWindow(guides[k].h, SW_HIDE); guides[k].on = false; } }

// ---- moving and resizing with the mouse ----------------------------------
static void dragTo(Tile& t, POINT c) {
    HMONITOR m = MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST);
    if (m != t.mon) {
        float ns = scaleOf(m);
        t.gx *= ns / t.s; t.gy *= ns / t.s;
        t.mon = m; t.s = ns;
    }
    RectF a = areaOf(m), b = t.bodyPx();
    float x = c.x - t.gx, y = c.y - t.gy, sx = x, sy = y;
    Line gx{}, gy{};
    bool hx = false, hy = false;
    Lines k;
    if (snapping()) {
        k = linesFor(t);
        RectF me = rectWH(x, y, b.w(), b.h());
        float bx = 8 * t.s, by = bx;
        auto tryLine = [&](const std::vector<Line>& set, float v, float& best, float& out, float cur, Line& g, bool& has) {
            if (auto q = closest(set, v, best, me)) { best = fabsf(q->v - v); out = cur + q->v - v; g = *q; has = true; }
        };
        tryLine(k.l, me.l, bx, sx, x, gx, hx); tryLine(k.r, me.r, bx, sx, x, gx, hx); tryLine(k.cx, me.cx(), bx, sx, x, gx, hx);
        tryLine(k.t, me.t, by, sy, y, gy, hy); tryLine(k.b, me.b, by, sy, y, gy, hy); tryLine(k.cy, me.cy(), by, sy, y, gy, hy);
        // otherwise, the desktop's empty icon places, which start at the corner of the screen
        float cw = cellPx.cx * t.s / cellScale, ch = cellPx.cy * t.s / cellScale;
        if (cw > 20 && ch > 20) {
            float n = std::max(1.f, ceilf((b.w() + 2 * SIDEGAP * t.s) / cw - .05f)), off = (n * cw - b.w()) / 2;
            float v = a.l + std::round((x - off - a.l) / cw) * cw + off, u = a.t + std::round((y - TOPGAP * t.s - a.t) / ch) * ch + TOPGAP * t.s;
            if (!hx && fabsf(v - x) < 8 * t.s) sx = v;
            if (!hy && fabsf(u - y) < 8 * t.s) sy = u;
        }
    }
    auto taken = othersOn(t);
    RectF s = t.slotOf(rectWH(sx, sy, b.w(), b.h())), want = s;
    bool free = nearestFree(s, taken, a);
    if (free && (fabsf(s.l - want.l) > 1 || fabsf(s.t - want.t) > 1)) { // blocked there: slide along the neighbour, following the mouse exactly
        s = t.slotOf(rectWH(x, y, b.w(), b.h()));
        free = nearestFree(s, taken, a);
        hx = hy = false;
    }
    if (!free) { hideGuides(); return; }
    moveSlot(t, s);
    t.draw();
    RectF me = t.bodyPx();
    if (hx) guide(0, true, gx.v, me, gx.of, t.s); else noGuide(0);
    if (hy) guide(1, false, gy.v, me, gy.of, t.s); else noGuide(1);
}
static int edgeAt(const Tile& t, POINT c) { // which edges are under the mouse
    if (g_settings.locked) return 0;
    RectF b = t.bodyPx();
    float in = std::min(6 * t.s, std::min(b.w(), b.h()) / 7), out = 5 * t.s, corner = std::min(14 * t.s, std::min(b.w(), b.h()) / 4);
    float x = (float)c.x, y = (float)c.y;
    if (x < b.l - out || x > b.r + out || y < b.t - out || y > b.b + out) return 0;
    int e = (x < b.l + in ? 1 : x > b.r - in ? 2 : 0) | (y < b.t + in ? 4 : y > b.b - in ? 8 : 0);
    if (e) { // near a corner, take both edges
        if (x < b.l + corner) e |= 1; else if (x > b.r - corner) e |= 2;
        if (y < b.t + corner) e |= 4; else if (y > b.b - corner) e |= 8;
    }
    return e;
}
static void resizeTo(Tile& t, POINT c) {
    auto w = t.w();
    if (!w) return;
    float dx = (float)(c.x - t.start.x), dy = (float)(c.y - t.start.y), s = t.s;
    RectF r = t.from, a = areaOf(t.mon);
    if (t.edge & 1) r.l += dx;
    if (t.edge & 2) r.r += dx;
    if (t.edge & 4) r.t += dy;
    if (t.edge & 8) r.b += dy;
    auto setW = [&](float v) { if (t.edge & 1) r.l = r.r - v; else r.r = r.l + v; };
    auto setH = [&](float v) { if (t.edge & 4) r.t = r.b - v; else r.b = r.t + v; };
    setW(std::max(MINSIZE * s, r.w()));
    setH(std::max(MINSIZE * s, r.h()));
    Lines k;
    const Line *gx = nullptr, *gy = nullptr;
    if (snapping()) { // the moving edge lines up with the same edge of an icon or a wallet; failing that, with whole desktop icons
        k = linesFor(t);
        float reach = 9 * s;
        if (t.edge & 1) { if ((gx = closest(k.l, r.l, reach, r))) r.l = gx->v; }
        if (t.edge & 2) { if ((gx = closest(k.r, r.r, reach, r))) r.r = gx->v; }
        if (t.edge & 4) { if ((gy = closest(k.t, r.t, reach, r))) r.t = gy->v; }
        if (t.edge & 8) { if ((gy = closest(k.b, r.b, reach, r))) r.b = gy->v; }
        if (r.w() < MINSIZE * s - 1) { setW(MINSIZE * s); gx = nullptr; }
        if (r.h() < MINSIZE * s - 1) { setH(MINSIZE * s); gy = nullptr; }
        if (t.edge & 3 && !gx) for (int n = 1; n <= 8; ++n) if (float z = cellSize(n, 1).w * s; fabsf(z - r.w()) < 6 * s) { setW(z); break; }
        if (t.edge & 12 && !gy) for (int n = 1; n <= 8; ++n) if (float z = cellSize(1, n).h * s; fabsf(z - r.h()) < 6 * s) { setH(z); break; }
    }
    // not past the screen, and not into a neighbour
    RectF q = t.slotOf(r);
    if (t.edge & 1 && q.l < a.l) r.l += a.l - q.l;
    if (t.edge & 2 && q.r > a.r) r.r -= q.r - a.r;
    if (t.edge & 4 && q.t < a.t) r.t += a.t - q.t;
    if (t.edge & 8 && q.b > a.b) r.b -= q.b - a.b;
    RectF was = t.slotOf(t.from);
    for (auto& o : othersOn(t)) {
        q = t.slotOf(r);
        if (!hits(q, o) || hits(was, o)) continue;
        float cx = t.edge & 1 ? o.r - q.l : t.edge & 2 ? q.r - o.l : 1e9f, cy = t.edge & 4 ? o.b - q.t : t.edge & 8 ? q.b - o.t : 1e9f;
        if (cx > r.w() - MINSIZE * s) cx = 1e9f;
        if (cy > r.h() - MINSIZE * s) cy = 1e9f;
        if (cx >= 1e9f && cy >= 1e9f) return; // no room this way
        if (cx <= cy) setW(r.w() - cx); else setH(r.h() - cy);
    }
    w->cellsX = w->cellsY = 0;
    w->w = std::round(r.w() / s * 4) / 4; w->h = std::round(r.h() / s * 4) / 4;
    for (int i = 1; i <= 8; ++i) for (int j = 1; j <= 8; ++j) // exactly a number of icons: follow the desktop from now on
        if (auto k = cellSize(i, j); fabsf(k.w - w->w) < .6f && fabsf(k.h - w->h) < .6f) { w->cellsX = i; w->cellsY = j; }
    auto z = t.size();
    t.x = t.edge & 1 ? r.r - z.w * s : r.l;
    t.y = t.edge & 4 ? r.b - z.h * s : r.t;
    t.draw();
    RectF me = t.bodyPx(); // the line shows only when the edge really ended up there
    if (gx && fabsf((t.edge & 1 ? me.l : me.r) - gx->v) < 1.5f) guide(0, true, gx->v, me, gx->of, s); else noGuide(0);
    if (gy && fabsf((t.edge & 4 ? me.t : me.b) - gy->v) < 1.5f) guide(1, false, gy->v, me, gy->of, s); else noGuide(1);
}
static LPCWSTR cursorFor(int e) {
    if (e == 5 || e == 10) return IDC_SIZENWSE;
    if (e == 6 || e == 9) return IDC_SIZENESW;
    return e & 3 ? IDC_SIZEWE : e & 12 ? IDC_SIZENS : IDC_ARROW;
}
static POINT eventPos() { DWORD p = GetMessagePos(); return {GET_X_LPARAM(p), GET_Y_LPARAM(p)}; }
static LRESULT CALLBACK tileProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    auto t = (Tile*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!t) return DefWindowProcW(h, m, wp, lp);
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_WINDOWPOSCHANGING: {
        auto p = (WINDOWPOS*)lp;
        if (!(p->flags & SWP_NOZORDER) && !inFront(*t)) p->hwndInsertAfter = HWND_BOTTOM; // stay on the desktop, behind windows
        return 0;
    }
    case WM_DPICHANGED: return 0; // handled by layoutTiles
    case WM_SETCURSOR: SetCursor(LoadCursorW(nullptr, cursorFor(t->edge ? t->edge : t->drag ? 0 : edgeAt(*t, eventPos())))); return TRUE;
    case WM_LBUTTONDOWN:
        t->down = true; t->drag = false;
        t->start = eventPos(); // where the click happened, not where the mouse is by now
        t->gx = t->start.x - t->x; t->gy = t->start.y - t->y;
        t->from = t->bodyPx();
        t->pressed = !edgeAt(*t, t->start) && t->direct() ? t->iconAt(t->start) : -1;
        if (t->pressed >= 0) t->draw();
        SetCapture(h);
        return 0;
    case WM_MOUSEMOVE: {
        if (!t->track) {
            TRACKMOUSEEVENT e{sizeof e, TME_LEAVE, h, 0};
            t->track = TrackMouseEvent(&e);
            t->hoverTo = 1;
            SetTimer(h, 1, 15, nullptr);
        }
        if (t->down) {
            POINT c = eventPos();
            if (!t->drag && !t->edge && !g_settings.locked && (abs(c.x - t->start.x) > 5 * t->s || abs(c.y - t->start.y) > 5 * t->s)) {
                closePanels();
                t->edge = edgeAt(*t, t->start);
                if (!t->edge) t->drag = true;
                t->pressed = -1;
                if (g_settings.snap) t->icons = shellx::desktopIcons();
            }
            if (t->edge) resizeTo(*t, c);
            else if (t->drag) dragTo(*t, c);
        }
        t->hoverAt(eventPos());
        return 0;
    }
    case WM_MOUSELEAVE: t->track = false; t->hoverTo = 0; t->over = -1; SetTimer(h, 1, 15, nullptr); return 0;
    case WM_CAPTURECHANGED:
        if (t->drag || t->edge) {
            t->drag = false; t->edge = 0;
            hideGuides();
            remember(*t);
            saveStore();
            lookChangedOutside();
        }
        t->down = false;
        if (t->pressed >= 0) { t->pressed = -1; t->draw(); }
        return 0;
    case WM_LBUTTONUP: {
        bool click = t->down && !t->drag && !t->edge;
        std::wstring id = t->id, item;
        int i = t->pressed;
        auto w = t->w();
        if (click && w && i >= 0) {
            int shown = (int)t->slots().size(), n = (int)w->items.size();
            if (t->iconAt(eventPos()) != i) click = false;              // let go somewhere else: nothing happens
            else if (i < n && !(i == shown - 1 && n > shown)) item = w->items[i].id;
        }
        ReleaseCapture();
        if (!click) return 0;
        if (!item.empty()) { closePanels(); startItem(id, item); } else openWallet(id);
        return 0;
    }
    case WM_RBUTTONUP: {
        POINT c; GetCursorPos(&c);
        auto w = t->w();
        int i = t->direct() ? t->iconAt(eventPos()) : -1, shown = (int)t->slots().size();
        closePanels();
        if (!w) return 0;
        if (i >= 0 && !(i == shown - 1 && (int)w->items.size() > shown)) showItemMenu(w, w->items[i].id, c, g_main);
        else showWalletMenu(w, c, g_main);
        return 0;
    }
    case WM_TIMER: {
        float d = t->hoverTo - t->hover;
        t->hover = fabsf(d) < .06f ? t->hoverTo : t->hover + d * .35f;
        bool busy = t->hover != t->hoverTo;
        auto sl = t->slots();
        t->pop.resize(sl.size(), 0);
        for (int i = 0; i < (int)sl.size(); ++i) { // the icon under the mouse pops out, its neighbours follow a little
            float to = 0;
            if (t->over >= 0 && t->over < (int)sl.size()) {
                float away = hypotf(sl[i].cx() - sl[t->over].cx(), sl[i].cy() - sl[t->over].cy()) / sl[i].w();
                to = i == t->over ? 1.f : away < 1.6f ? .22f : 0.f;
            }
            float k = to - t->pop[i];
            t->pop[i] = fabsf(k) < .03f ? to : t->pop[i] + k * .32f;
            busy |= t->pop[i] != to;
        }
        if (!busy) KillTimer(h, 1);
        t->draw();
        return 0;
    }
    }
    return DefWindowProcW(h, m, wp, lp);
}

void healTiles() { for (auto& t : tiles) if (t->open && !panelExists(t->id)) setTileOpen(t->id, false); } // never leave a tile hidden
void refreshWallet(const std::wstring& id) {
    if (auto t = tileOf(id)) t->draw();
    panelRefresh(id);
}
static void freeTile(Tile& t) {
    t.tip.kill();
    RevokeDragDrop(t.h);
    SetWindowLongPtrW(t.h, GWLP_USERDATA, 0);
    DestroyWindow(t.h);
}
void rebuildTiles() {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW c{sizeof c};
        c.style = 0; c.lpfnWndProc = tileProc; c.hInstance = g_inst; c.lpszClassName = L"AppWalletTile";
        c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        RegisterClassExW(&c);
        c.lpfnWndProc = DefWindowProcW; c.lpszClassName = L"AppWalletGuide";
        RegisterClassExW(&c);
        reg = true;
    }
    for (size_t i = tiles.size(); i--;) if (!findWallet(tiles[i]->id)) { freeTile(*tiles[i]); tiles.erase(tiles.begin() + i); }
    std::vector<Tile*> fresh;
    for (auto& w : g_wallets) {
        if (tileOf(w->id)) continue;
        auto t = std::make_unique<Tile>();
        Tile* p = t.get();
        t->id = w->id;
        t->h = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"AppWalletTile", w->name.c_str(), WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, g_inst, nullptr);
        SetWindowLongPtrW(t->h, GWLP_USERDATA, (LONG_PTR)p);
        IDropTarget* d = makeDropTarget(t->h, [p] { return p->w(); }, [p](bool on) { if (p->hot != on) { p->hot = on; p->draw(); } });
        RegisterDragDrop(t->h, d);
        d->Release();
        if (w->placed) place(*t);
        else {
            POINT cp; GetCursorPos(&cp);
            std::vector<RectF> taken;
            HMONITOR m = MonitorFromPoint(tiles.empty() ? POINT{0, 0} : cp, MONITOR_DEFAULTTOPRIMARY);
            for (auto& o : tiles) if (o->mon == m) taken.push_back(o->slot());
            for (auto& r : iconPlaces()) taken.push_back(r); // not on top of the desktop's icons
            autoPlace(*t, taken, m);
        }
        tiles.push_back(std::move(t));
        fresh.push_back(p);
    }
    layoutTiles();
    for (auto t : fresh) ShowWindow(t->h, SW_SHOWNOACTIVATE);
    applyZOrder();
}

// ---- drag and drop from the desktop or File Explorer ---------------------
class WalletDrop : public IDropTarget {
    LONG n = 1; HWND h; std::function<WalletPtr()> wallet; std::function<void(bool)> hot;
    Com<IDropTargetHelper> help; bool ok = false;
    static DWORD effect(DWORD allowed) { return allowed & DROPEFFECT_LINK ? DROPEFFECT_LINK : allowed & DROPEFFECT_COPY ? DROPEFFECT_COPY : DROPEFFECT_NONE; }
public:
    WalletDrop(HWND h, std::function<WalletPtr()> w, std::function<void(bool)> f) : h(h), wallet(w), hot(f) {
        CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IDropTargetHelper), help.putv());
    }
    virtual ~WalletDrop() {}
    STDMETHODIMP QueryInterface(REFIID r, void** p) override {
        if (r == IID_IUnknown || r == IID_IDropTarget) { *p = static_cast<IDropTarget*>(this); AddRef(); return S_OK; }
        *p = nullptr; return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&n); }
    STDMETHODIMP_(ULONG) Release() override { LONG c = InterlockedDecrement(&n); if (!c) delete this; return c; }
    STDMETHODIMP DragEnter(IDataObject* d, DWORD, POINTL p, DWORD* e) override {
        ok = shellx::acceptable(d);
        *e = ok ? effect(*e) : DROPEFFECT_NONE;
        POINT q{p.x, p.y};
        if (help) help->DragEnter(h, d, &q, *e);
        if (ok) hot(true);
        return S_OK;
    }
    STDMETHODIMP DragOver(DWORD, POINTL p, DWORD* e) override {
        *e = ok ? effect(*e) : DROPEFFECT_NONE;
        POINT q{p.x, p.y};
        if (help) help->DragOver(&q, *e);
        return S_OK;
    }
    STDMETHODIMP DragLeave() override { if (help) help->DragLeave(); hot(false); return S_OK; }
    STDMETHODIMP Drop_(IDataObject* d, POINTL p, DWORD* e) {
        *e = ok ? effect(*e) : DROPEFFECT_NONE;
        POINT q{p.x, p.y};
        if (help) help->Drop(d, &q, *e);
        hot(false);
        auto w = wallet();
        if (!ok || !w) return S_OK;
        auto add = shellx::fromDataObject(d);
        addToWallet(w, add);
        return S_OK;
    }
    STDMETHODIMP Drop(IDataObject* d, DWORD, POINTL p, DWORD* e) override { return Drop_(d, p, e); }
};
IDropTarget* makeDropTarget(HWND h, std::function<WalletPtr()> w, std::function<void(bool)> f) { return new WalletDrop(h, w, f); }
