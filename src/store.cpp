// Saves the wallets as readable JSON in %APPDATA%\App Wallet
#include "common.h"
#include <cstdio>

std::vector<WalletPtr> g_wallets;
Settings g_settings;

static std::wstring knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &p)) && p) s = p;
    CoTaskMemFree(p);
    return s;
}
std::wstring dataDir() {
    static std::wstring d;
    if (d.empty()) {
        d = knownFolder(FOLDERID_RoamingAppData) + L"\\" APP_NAME;
        CreateDirectoryW(d.c_str(), nullptr);
    }
    return d;
}
std::wstring shortcutsDir() {
    static std::wstring d;
    if (d.empty()) {
        d = dataDir() + L"\\shortcuts";
        CreateDirectoryW(d.c_str(), nullptr);
    }
    return d;
}
std::wstring newId() {
    GUID g;
    CoCreateGuid(&g);
    wchar_t b[40];
    swprintf(b, 40, L"%08lx%04x%04x", (unsigned long)g.Data1, g.Data2, g.Data3);
    return b;
}
WalletPtr findWallet(const std::wstring& id) {
    for (auto& w : g_wallets) if (w->id == id) return w;
    return nullptr;
}

// ---- JSON ----------------------------------------------------------------
struct J {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    bool b = false; double n = 0; std::wstring s;
    std::vector<J> a; std::vector<std::pair<std::wstring, J>> o;
    const J* get(const wchar_t* k) const { for (auto& p : o) if (p.first == k) return &p.second; return nullptr; }
    std::wstring str(const wchar_t* k, const std::wstring& d = L"") const { auto j = get(k); return j && j->t == Str ? j->s : d; }
    double num(const wchar_t* k, double d) const { auto j = get(k); return j && j->t == Num ? j->n : d; }
    bool flag(const wchar_t* k, bool d) const { auto j = get(k); return j && j->t == Bool ? j->b : d; }
};
struct Parser {
    const wchar_t* p; const wchar_t* e; bool ok = true; int depth = 0;
    void ws() { while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r' || *p == 0xFEFF)) ++p; }
    bool lit(const wchar_t* w) { size_t n = wcslen(w); if ((size_t)(e - p) >= n && !wcsncmp(p, w, n)) { p += n; return true; } return false; }
    std::wstring string() {
        std::wstring r;
        if (p >= e || *p != '"') { ok = false; return r; }
        ++p;
        while (p < e && *p != '"') {
            if (*p == '\\' && p + 1 < e) {
                ++p;
                switch (*p) {
                case 'n': r += L'\n'; break;
                case 't': r += L'\t'; break;
                case 'r': r += L'\r'; break;
                case 'b': r += L'\b'; break;
                case 'f': r += L'\f'; break;
                case 'u': {
                    unsigned v = 0;
                    for (int i = 0; i < 4 && p + 1 < e; ++i) {
                        ++p;
                        wchar_t c = *p;
                        v = v * 16 + (c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : 0);
                    }
                    r += (wchar_t)v;
                    break;
                }
                default: r += *p;
                }
                ++p;
            } else r += *p++;
        }
        if (p < e) ++p; else ok = false;
        return r;
    }
    J value() {
        J j;
        if (++depth > 32) { ok = false; return j; }
        ws();
        if (p >= e) { ok = false; --depth; return j; }
        if (*p == '{') {
            ++p; j.t = J::Obj; ws();
            if (p < e && *p == '}') { ++p; --depth; return j; }
            while (ok) {
                ws(); auto k = string(); ws();
                if (p >= e || *p != ':') { ok = false; break; }
                ++p; j.o.emplace_back(k, value()); ws();
                if (p < e && *p == ',') { ++p; continue; }
                if (p < e && *p == '}') { ++p; break; }
                ok = false;
            }
        } else if (*p == '[') {
            ++p; j.t = J::Arr; ws();
            if (p < e && *p == ']') { ++p; --depth; return j; }
            while (ok) {
                j.a.push_back(value()); ws();
                if (p < e && *p == ',') { ++p; continue; }
                if (p < e && *p == ']') { ++p; break; }
                ok = false;
            }
        } else if (*p == '"') { j.t = J::Str; j.s = string(); }
        else if (lit(L"true")) { j.t = J::Bool; j.b = true; }
        else if (lit(L"false")) { j.t = J::Bool; }
        else if (lit(L"null")) {}
        else {
            wchar_t* end = nullptr;
            j.t = J::Num; j.n = wcstod(p, &end);
            if (end == p) ok = false; else p = end;
        }
        --depth;
        return j;
    }
};
static std::wstring q(const std::wstring& s) {
    std::wstring r = L"\"";
    for (wchar_t c : s) {
        if (c == '"') r += L"\\\"";
        else if (c == '\\') r += L"\\\\";
        else if (c < 32) { wchar_t b[8]; swprintf(b, 8, L"\\u%04x", c); r += b; }
        else r += c;
    }
    return r + L"\"";
}
static std::wstring n(double v) { wchar_t b[32]; swprintf(b, 32, L"%.2f", v); for (auto c = b; *c; ++c) if (*c == ',') *c = '.'; return b; }
static const wchar_t* tf(bool b) { return b ? L"true" : L"false"; }

static bool readFile(const std::wstring& path, std::wstring& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD sz = GetFileSize(f, nullptr), got = 0;
    std::string b(sz, 0);
    bool ok = sz != INVALID_FILE_SIZE && sz < 32u * 1024 * 1024 && ReadFile(f, b.data(), sz, &got, nullptr) && got == sz;
    CloseHandle(f);
    if (!ok || !sz) return false;
    int c = MultiByteToWideChar(CP_UTF8, 0, b.data(), (int)sz, nullptr, 0);
    out.resize(c);
    MultiByteToWideChar(CP_UTF8, 0, b.data(), (int)sz, out.data(), c);
    return true;
}
static bool parseStore(const std::wstring& text) {
    Parser ps{text.data(), text.data() + text.size()};
    J root = ps.value();
    if (!ps.ok || root.t != J::Obj) return false;
    auto ws = root.get(L"wallets");
    if (!ws || ws->t != J::Arr) return false;
    g_wallets.clear();
    if (auto s = root.get(L"settings")) {
        g_settings.theme = (int)clampf((float)s->num(L"theme", 0), 0, 2);
        g_settings.desktopIcons = (int)clampf((float)s->num(L"desktopIcons", 0), 0, 2);
        g_settings.locked = s->flag(L"locked", false);
    }
    for (auto& j : ws->a) {
        auto w = std::make_shared<Wallet>();
        w->id = j.str(L"id", newId());
        w->name = j.str(L"name", L"Wallet");
        w->color = (uint32_t)wcstoul(j.str(L"color", L"3457A6").c_str(), nullptr, 16) & 0xFFFFFF;
        if (j.get(L"w")) {
            w->cellsX = (int)clampf((float)j.num(L"cellsX", 0), 0, 8);
            w->cellsY = (int)clampf((float)j.num(L"cellsY", 0), 0, 8);
            w->w = clampf((float)j.num(L"w", 92), 32, 1200);
            w->h = clampf((float)j.num(L"h", 92), 32, 1200);
            w->clear = clampf((float)j.num(L"clear", 0), 0, 1);
            w->clearOutline = j.flag(L"clearOutline", true);
            w->outline = clampf((float)j.num(L"outline", 6), 0, 24);
            w->corner = clampf((float)j.num(L"corner", .47), 0, 1);
            w->back = (int)clampf((float)j.num(L"back", 0), 0, 2);
            w->showName = j.flag(L"showName", true);
        } else { // saved by version 1.0: keep it looking the same
            int z = (int)clampf((float)j.num(L"size", 1), 0, 2);
            w->w = w->h = z == 0 ? 72.f : z == 2 ? 116.f : 92.f;
            w->outline = std::round(w->w * .072f);
        }
        w->onTop = j.flag(L"onTop", false);
        w->monitor = j.str(L"monitor");
        w->fromRight = j.flag(L"fromRight", true);
        w->fromBottom = j.flag(L"fromBottom", false);
        w->dx = j.num(L"dx", 28);
        w->dy = j.num(L"dy", 28);
        w->placed = true;
        if (auto its = j.get(L"items")) for (auto& k : its->a) {
            Item it;
            it.id = k.str(L"id", newId());
            it.name = k.str(L"name");
            it.target = k.str(L"target");
            it.copy = k.str(L"copy");
            it.shell = k.flag(L"shell", false);
            it.fromDesktop = k.flag(L"fromDesktop", false);
            if (!it.target.empty() || !it.copy.empty()) w->items.push_back(it);
        }
        g_wallets.push_back(w);
    }
    return true;
}
bool loadStore() {
    std::wstring f = dataDir() + L"\\wallets.json", t;
    if (readFile(f, t) && parseStore(t)) return true;
    t.clear();
    if (readFile(f + L".bak", t) && parseStore(t)) return true; // last good copy
    return false;
}
bool saveStore() {
    std::wstring o = L"{\n  \"version\": 2,\n  \"settings\": { \"theme\": " + std::to_wstring(g_settings.theme) +
        L", \"desktopIcons\": " + std::to_wstring(g_settings.desktopIcons) + L", \"locked\": " + tf(g_settings.locked) + L" },\n  \"wallets\": [";
    bool fw = true;
    for (auto& w : g_wallets) {
        wchar_t col[8];
        swprintf(col, 8, L"%06X", w->color);
        o += fw ? L"\n" : L",\n"; fw = false;
        o += L"    {\n      \"id\": " + q(w->id) + L", \"name\": " + q(w->name) + L", \"color\": \"" + col + L"\", \"onTop\": " + tf(w->onTop) +
            L",\n      \"cellsX\": " + std::to_wstring(w->cellsX) + L", \"cellsY\": " + std::to_wstring(w->cellsY) + L", \"w\": " + n(w->w) + L", \"h\": " + n(w->h) +
            L", \"clear\": " + n(w->clear) + L", \"clearOutline\": " + tf(w->clearOutline) + L", \"outline\": " + n(w->outline) + L", \"corner\": " + n(w->corner) +
            L", \"back\": " + std::to_wstring(w->back) + L", \"showName\": " + tf(w->showName) + L",\n      \"monitor\": " + q(w->monitor) + L", \"fromRight\": " + tf(w->fromRight) + L", \"fromBottom\": " + tf(w->fromBottom) +
            L", \"dx\": " + n(w->dx) + L", \"dy\": " + n(w->dy) + L",\n      \"items\": [";
        bool fi = true;
        for (auto& i : w->items) {
            o += fi ? L"\n" : L",\n"; fi = false;
            o += L"        { \"id\": " + q(i.id) + L", \"name\": " + q(i.name) + L", \"target\": " + q(i.target) + L", \"copy\": " + q(i.copy) +
                L", \"shell\": " + tf(i.shell) + L", \"fromDesktop\": " + tf(i.fromDesktop) + L" }";
        }
        o += w->items.empty() ? L"]\n    }" : L"\n      ]\n    }";
    }
    o += g_wallets.empty() ? L"]\n}\n" : L"\n  ]\n}\n";

    int c = WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), nullptr, 0, nullptr, nullptr);
    std::string b(c, 0);
    WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), b.data(), c, nullptr, nullptr);
    std::wstring f = dataDir() + L"\\wallets.json", tmp = f + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wr = 0;
    bool ok = WriteFile(h, b.data(), (DWORD)b.size(), &wr, nullptr) && wr == b.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) { DeleteFileW(tmp.c_str()); return false; }
    CopyFileW(f.c_str(), (f + L".bak").c_str(), FALSE);
    return MoveFileExW(tmp.c_str(), f.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
