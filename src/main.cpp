// App Wallet - start-up, tray icon, menus
#include "common.h"

HINSTANCE g_inst;
HWND g_main;
static HWND probe;           // sits at the bottom, tells us when Win+D brings the desktop forward
static bool showingDesktop = false, peek = false;
static HWND peekOver;        // the window that was active when "Show wallets" was used
static UINT msgTaskbar, msgShow, msgQuit;
static HWINEVENTHOOK hook;

// Blue, teal, green, olive, orange, red, plum, violet, steel, graphite: all readable with white text
const std::vector<uint32_t> kColors = {0x2F5BB7, 0x0F7674, 0x2E7A46, 0x7D6510, 0xB2541B, 0xB33745, 0x8E3B83, 0x5D49B4, 0x3A6B8C, 0x454B57};

bool walletsInFront() { return showingDesktop || peek; }

// ---- "Show desktop" (Win+D) ----------------------------------------------
// Windows then puts the desktop in front of every normal window. The wallets go in front of it for as long as that lasts.
static HWND desktopHost() {
    HWND s = GetShellWindow();
    if (s && FindWindowExW(s, nullptr, L"SHELLDLL_DefView", nullptr)) return s;
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"WorkerW", nullptr));) if (FindWindowExW(w, nullptr, L"SHELLDLL_DefView", nullptr)) return w;
    return nullptr;
}
static bool behindDesktop(HWND h) {
    HWND d = desktopHost();
    if (!d || !IsWindowVisible(d)) return false;
    for (HWND w = GetWindow(d, GW_HWNDNEXT); w; w = GetWindow(w, GW_HWNDNEXT)) if (w == h) return true;
    return false;
}
// behind every normal window, but still in front of the desktop itself
void sendToDesktop(HWND h) {
    const UINT f = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING;
    SetWindowPos(h, HWND_BOTTOM, 0, 0, 0, 0, f);
    if (behindDesktop(h)) { // Windows normally keeps the desktop last by itself; make sure
        HWND before = GetWindow(desktopHost(), GW_HWNDPREV);
        SetWindowPos(h, before && !(GetWindowLongW(before, GWL_EXSTYLE) & WS_EX_TOPMOST) ? before : HWND_TOP, 0, 0, 0, 0, f);
    }
}
static void checkDesktop() {
    if (peek) { // over as soon as the person goes to another window
        HWND f = GetForegroundWindow();
        DWORD pid = 0;
        if (f) GetWindowThreadProcessId(f, &pid);
        if (f && f != peekOver && pid != GetCurrentProcessId()) { peek = false; applyZOrder(); }
    }
    bool on = behindDesktop(probe);
    if (on == showingDesktop) return;
    showingDesktop = on;
    applyZOrder();
    SetTimer(g_main, 2, on ? 250 : 800, nullptr); // a slow check as well, in case the event below is missed
}
static void CALLBACK onForeground(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    SetTimer(g_main, 3, 30, nullptr); // the window order settles a moment later
}
void peekWallets() {
    if (g_wallets.empty()) { newWallet(); return; }
    SetForegroundWindow(g_main);
    peekOver = GetForegroundWindow();
    peek = true;
    applyZOrder();
}

// ---- shared actions ------------------------------------------------------
void requestIcons(const Wallet& w) { for (auto& i : w.items) iconRequest(i.id, i.target, i.shell, i.copy, false, i.icon); }

int addToWallet(WalletPtr w, std::vector<shellx::Added>& add) {
    auto job = new AfterDrop{w->id, {}, {}};
    int n = 0;
    for (auto& a : add) {
        bool dup = false;
        for (auto& i : w->items) if (!dup && shellx::same(i, a.item)) { dup = true; if (!a.desktopFile.empty()) { job->files.push_back(a.desktopFile); job->itemIds.push_back(i.id); } }
        if (dup) { shellx::dropCopy(a.item); continue; }
        w->items.push_back(a.item);
        if (!a.desktopFile.empty()) { job->files.push_back(a.desktopFile); job->itemIds.push_back(a.item.id); }
        ++n;
    }
    requestIcons(*w);
    if (n) saveStore();
    refreshWallet(w->id);
    lookChangedOutside();
    if (job->files.empty()) delete job; else PostMessageW(g_main, WM_APP_AFTERDROP, 0, (LPARAM)job);
    return n;
}
// Removed icons are kept until the app closes, so "Undo" can bring them back
struct Removed { std::wstring wallet; Item it; size_t at; };
static std::vector<Removed> trash;
static void emptyTrash(size_t keep) { while (trash.size() > keep) { shellx::dropCopy(trash.front().it); iconForget(trash.front().it.id); trash.erase(trash.begin()); } }
void removeItem(WalletPtr w, const std::wstring& id) {
    for (size_t i = 0; i < w->items.size(); ++i) if (w->items[i].id == id) {
        trash.push_back({w->id, w->items[i], i});
        emptyTrash(40);
        w->items.erase(w->items.begin() + i);
        saveStore();
        panelRemoved(w->id);
        refreshWallet(w->id);
        lookChangedOutside();
        return;
    }
}
bool canUndoRemove(const std::wstring& id, std::wstring* name) {
    for (size_t i = trash.size(); i--;) if (trash[i].wallet == id) { if (name) *name = trash[i].it.name; return true; }
    return false;
}
void undoRemove(const std::wstring& id) {
    auto w = findWallet(id);
    for (size_t i = trash.size(); i-- && w;) if (trash[i].wallet == id) {
        w->items.insert(w->items.begin() + std::min(trash[i].at, w->items.size()), trash[i].it);
        trash.erase(trash.begin() + i);
        break;
    }
    if (w) requestIcons(*w);
    saveStore();
    refreshWallet(id);
    lookChangedOutside();
}
void moveItems(WalletPtr from, WalletPtr to, const std::vector<std::wstring>& ids) {
    if (!from || !to || from == to) return;
    for (auto& id : ids) for (size_t i = 0; i < from->items.size(); ++i) if (from->items[i].id == id) {
        to->items.push_back(from->items[i]);
        from->items.erase(from->items.begin() + i);
        break;
    }
    saveStore();
    refreshWallet(from->id);
    refreshWallet(to->id);
    lookChangedOutside();
}
void startItem(const std::wstring& wid, const std::wstring& iid, bool admin) {
    auto i = findItem(wid, iid);
    if (!i) return;
    ++i->uses;
    SetTimer(g_main, 6, 1500, nullptr); // counted for "Most used first", saved a moment later
    shellx::launch(*i, admin, wid);
}
void startAll(WalletPtr w) {
    size_t n = w->items.size();
    if (!n) return;
    if (n > 4 && askChoice(L"Start all " + std::to_wstring(n) + L" at once?", L"Everything in \x201C" + w->name + L"\x201D opens together. That can take a while with large programs.", {L"Start all", L"Cancel"}, 1, L"", nullptr) != 0) return;
    std::vector<std::wstring> ids;
    for (auto& i : w->items) ids.push_back(i.id);
    closePanels();
    for (auto& i : ids) startItem(w->id, i);
}
void addFiles(WalletPtr w, bool folders, HWND owner) {
    if (!owner) { closePanels(); SetForegroundWindow(g_main); }
    std::vector<shellx::Added> v;
    std::wstring id = w->id;
    for (auto& p : shellx::browse(owner, folders)) { shellx::Added a; if (shellx::fromPath(p, a)) v.push_back(a); }
    if (v.empty() || !findWallet(id)) return;
    addToWallet(w, v);
    if (!owner) openWallet(id);
}
static void duplicateWallet(WalletPtr w) {
    auto x = std::make_shared<Wallet>(*w);
    x->id = newId(); x->name = w->name + L" copy"; x->placed = false;
    for (auto& i : x->items) {
        i.id = newId(); i.fromDesktop = false; i.uses = 0;
        if (i.copy.empty()) continue;
        std::wstring n = i.id + PathFindExtensionW(i.copy.c_str());
        i.copy = CopyFileW((shortcutsDir() + L"\\" + i.copy).c_str(), (shortcutsDir() + L"\\" + n).c_str(), FALSE) ? n : L"";
    }
    g_wallets.push_back(x);
    requestIcons(*x);
    rebuildTiles();
    saveStore();
    lookChangedOutside();
}
static bool hotOk = true;
bool hotkeyWorks() { return hotOk; }
static void takeKeys() { // quick search from anywhere
    UnregisterHotKey(g_main, 1);
    hotOk = !g_settings.hotkey || RegisterHotKey(g_main, 1, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, g_settings.hotkey == 1 ? VK_SPACE : 'W');
}
void applySettings() {
    takeKeys();
    saveStore();
    for (auto& w : g_wallets) refreshWallet(w->id);
}
static void deleteWallet(WalletPtr w) {
    bool moved = false;
    for (auto& i : w->items) moved |= i.fromDesktop;
    bool back = moved;
    size_t n = w->items.size();
    std::wstring t = n == 0 ? L"It is empty." : n == 1 ? L"The program in it stays installed." : L"The " + std::to_wstring(n) + L" programs in it stay installed.";
    if (askChoice(L"Delete \x201C" + w->name + L"\x201D?", t, {L"Delete wallet", L"Cancel"}, 1, n ? L"Put its icons on the desktop" : L"", &back, true) != 0) return;
    if (n && back) for (auto& i : w->items) shellx::putOnDesktop(i);
    for (auto& i : w->items) { shellx::dropCopy(i); iconForget(i.id); }
    g_wallets.erase(std::remove(g_wallets.begin(), g_wallets.end(), w), g_wallets.end());
    panelRefresh(w->id); // closes its open window
    saveStore();
    rebuildTiles();
    lookChangedOutside();
}
static void afterDrop(AfterDrop* p) {
    std::unique_ptr<AfterDrop> j(p);
    int mode = g_settings.desktopIcons;
    if (mode == 2) return;
    size_t n = j->files.size();
    if (mode == 0) {
        bool always = false;
        auto w = findWallet(j->walletId);
        std::wstring wn = w ? w->name : L"the wallet";
        int r = askChoice(n == 1 ? L"Take the icon off the desktop?" : L"Take the " + std::to_wstring(n) + L" icons off the desktop?",
            (n == 1 ? L"It is in \x201C" : L"They are in \x201C") + wn + L"\x201D now. The desktop " + (n == 1 ? L"shortcut goes" : L"shortcuts go") + L" to the Recycle Bin.",
            {L"Take off desktop", L"Keep on desktop"}, 1, L"Do the same every time", &always);
        if (always) { g_settings.desktopIcons = r == 0 ? 1 : 2; saveStore(); }
        if (r != 0) return;
    }
    // only when our own copy of the shortcut is safely in place
    std::vector<std::wstring> go;
    auto w = findWallet(j->walletId);
    if (!w) return;
    for (size_t i = 0; i < n; ++i) for (auto& it : w->items)
        if (it.id == j->itemIds[i] && !it.copy.empty() && GetFileAttributesW((shortcutsDir() + L"\\" + it.copy).c_str()) != INVALID_FILE_ATTRIBUTES) go.push_back(j->files[i]);
    shellx::recycle(go);
    for (size_t i = 0; i < n; ++i) if (GetFileAttributesW(j->files[i].c_str()) == INVALID_FILE_ATTRIBUTES)
        for (auto& it : w->items) if (it.id == j->itemIds[i]) it.fromDesktop = true;
    saveStore();
}

// ---- menus ---------------------------------------------------------------
static const struct { int x, y; const wchar_t* name; } kSizes[] = {{1, 1, L"One desktop icon"}, {2, 1, L"Two icons, side by side"}, {1, 2, L"Two icons, one above the other"}, {2, 2, L"Four icons"}};
enum { M_OPEN = 1, M_ADD, M_BROWSE, M_EDIT, M_TOP, M_NEW, M_DELETE, M_QUIT, M_SHOW, M_ADMIN, M_LOC, M_RENAME, M_DESK, M_REMOVE, M_LOOKALL,
       M_MAIN, M_FOLDER, M_ALL, M_COPY, M_ICON, M_OWNICON, M_FIND, M_NAME, M_SETTINGS, M_FIT, M_AZ, M_USED, M_FOLDERS, M_BACK,
       M_SIZE = 40, M_MOVE = 1000, M_LIST = 3000 };
static void add(HMENU m, UINT id, const std::wstring& s, bool check = false, bool gray = false) { AppendMenuW(m, MF_STRING | (check ? MF_CHECKED : 0) | (gray ? MF_GRAYED : 0), id, s.c_str()); }
static void addRadio(HMENU m, UINT id, const wchar_t* s, bool on) {
    MENUITEMINFOW i{sizeof i};
    i.fMask = MIIM_ID | MIIM_STRING | MIIM_FTYPE | MIIM_STATE;
    i.fType = MFT_RADIOCHECK; i.fState = on ? MFS_CHECKED : 0; i.wID = id; i.dwTypeData = (LPWSTR)s;
    InsertMenuItemW(m, GetMenuItemCount(m), TRUE, &i);
}
static void sep(HMENU m) { AppendMenuW(m, MF_SEPARATOR, 0, nullptr); }
static void sub(HMENU m, HMENU s, const wchar_t* t) { AppendMenuW(m, MF_POPUP, (UINT_PTR)s, t); }
static std::wstring amp(std::wstring s) { for (size_t i = 0; (i = s.find(L'&', i)) != std::wstring::npos; i += 2) s.insert(i, 1, L'&'); return s; }
static int track(HMENU m, POINT p, HWND owner) {
    panelHold(true);
    SetForegroundWindow(owner);
    int c = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(m);
    panelHold(false);
    return c;
}
static bool settingsCommand(int c) {
    if (c == M_NEW) newWallet();
    else if (c == M_LOOKALL) editLook(L"");
    else if (c == M_MAIN) openMain(Page::Programs);
    else if (c == M_SETTINGS) openMain(Page::Settings);
    else if (c == M_FIND) quickSearch();
    else if (c == M_QUIT) DestroyWindow(g_main);
    else return false;
    return true;
}
void showSortMenu(WalletPtr w, POINT pt, HWND owner) {
    static std::map<std::wstring, std::vector<std::wstring>> before; // the order before sorting
    HMENU m = CreatePopupMenu();
    add(m, M_AZ, L"By name, A to Z");
    add(m, M_USED, L"Most used first");
    add(m, M_FOLDERS, L"Folders first");
    if (before.count(w->id)) { sep(m); add(m, M_BACK, L"Back to my order"); }
    int c = track(m, pt, owner);
    if (!c || !findWallet(w->id)) return;
    auto& v = w->items;
    if (c == M_BACK) {
        auto o = before[w->id];
        auto rank = [&](const Item& i) { return std::find(o.begin(), o.end(), i.id) - o.begin(); };
        std::stable_sort(v.begin(), v.end(), [&](const Item& a, const Item& b) { return rank(a) < rank(b); });
        before.erase(w->id);
    } else {
        if (!before.count(w->id)) for (auto& i : v) before[w->id].push_back(i.id);
        std::stable_sort(v.begin(), v.end(), [&](const Item& a, const Item& b) {
            if (c == M_USED) return a.uses > b.uses;
            if (c == M_FOLDERS) return a.folder > b.folder;
            return StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0;
        });
    }
    saveStore();
    refreshWallet(w->id);
    lookChangedOutside();
}
void showWalletMenu(WalletPtr w, POINT pt, HWND owner) {
    HMENU m = CreatePopupMenu(), sz = CreatePopupMenu();
    if (!panelOpenFor(w->id)) { add(m, M_OPEN, L"Open"); SetMenuDefaultItem(m, M_OPEN, FALSE); }
    add(m, M_ADD, L"Add programs\x2026");
    add(m, M_FOLDER, L"Add folders\x2026");
    add(m, M_BROWSE, L"Add a file\x2026");
    if (w->items.size() > 1) add(m, M_ALL, L"Start all programs");
    sep(m);
    add(m, M_EDIT, L"Name, look and size\x2026");
    for (int i = 0; i < 4; ++i) addRadio(sz, M_SIZE + i, kSizes[i].name, w->cellsX == kSizes[i].x && w->cellsY == kSizes[i].y);
    sub(m, sz, L"Size");
    if (w->openCols || w->openRows) add(m, M_FIT, L"Fit the open wallet to its icons");
    add(m, M_TOP, L"Keep in front of other windows", w->onTop);
    add(m, M_COPY, L"Duplicate wallet");
    add(m, M_DELETE, L"Delete wallet\x2026");
    sep(m);
    add(m, M_NEW, L"New wallet\x2026");
    add(m, M_MAIN, L"Open " APP_NAME L" window");
    add(m, M_SETTINGS, L"Settings\x2026");
    add(m, M_QUIT, L"Quit " APP_NAME);
    int c = track(m, pt, owner);
    if (!findWallet(w->id)) return;
    switch (c) {
    case 0: return;
    case M_OPEN: openWallet(w->id); return;
    case M_ADD: pickPrograms(w); return;
    case M_BROWSE: addFiles(w, false, nullptr); return;
    case M_FOLDER: pickPrograms(w, true); return;
    case M_ALL: startAll(w); return;
    case M_COPY: closePanels(); duplicateWallet(w); return;
    case M_EDIT: editLook(w->id); return;
    case M_FIT: w->openCols = w->openRows = 0; saveStore(); refreshWallet(w->id); return;
    case M_TOP: w->onTop = !w->onTop; saveStore(); applyZOrder(); return;
    case M_DELETE: deleteWallet(w); return;
    }
    if (c >= M_SIZE && c < M_SIZE + 4) {
        w->cellsX = kSizes[c - M_SIZE].x; w->cellsY = kSizes[c - M_SIZE].y;
        closePanels();
        layoutTiles(w->id, true);
        saveStore();
        lookChangedOutside();
        return;
    }
    settingsCommand(c);
}
void showItemMenu(WalletPtr w, const std::wstring& id, POINT pt, HWND owner) {
    Item it;
    for (auto& i : w->items) if (i.id == id) it = i;
    if (it.id.empty()) return;
    HMENU m = CreatePopupMenu(), mv = CreatePopupMenu();
    add(m, M_OPEN, L"Open"); SetMenuDefaultItem(m, M_OPEN, FALSE);
    if (!it.folder) add(m, M_ADMIN, L"Run as administrator");
    add(m, M_LOC, L"Open file location");
    sep(m);
    add(m, M_RENAME, L"Rename\x2026");
    add(m, M_ICON, L"Change icon\x2026");
    if (!it.icon.empty()) add(m, M_OWNICON, L"Use its own icon again");
    UINT k = 0;
    std::vector<WalletPtr> others;
    for (auto& o : g_wallets) if (o != w) { others.push_back(o); add(mv, M_MOVE + k++, amp(o->name)); }
    if (k) sub(m, mv, L"Move to"); else DestroyMenu(mv);
    add(m, M_DESK, L"Put a shortcut on the desktop");
    sep(m);
    add(m, M_REMOVE, L"Remove from this wallet");
    int c = track(m, pt, owner);
    if (!findWallet(w->id)) return;
    if (c == M_OPEN || c == M_ADMIN) { if (g_settings.closeAfter) closePanels(); startItem(w->id, id, c == M_ADMIN); }
    else if (c == M_ICON || c == M_OWNICON) {
        panelHold(true);
        bool ok = c == M_OWNICON || shellx::pickIcon(owner == g_main ? nullptr : owner, it);
        panelHold(false);
        auto p = findItem(w->id, id);
        if (!ok || !p) return;
        p->icon = c == M_OWNICON ? L"" : it.icon;
        iconForget(id);
        requestIcons(*w);
        saveStore();
        refreshWallet(w->id);
    }
    else if (c == M_LOC) { closePanels(); shellx::openLocation(it); }
    else if (c == M_RENAME) renameItem(w, id);
    else if (c == M_DESK) shellx::putOnDesktop(it);
    else if (c == M_REMOVE) removeItem(w, id);
    else if (c >= M_MOVE && c < M_MOVE + (int)others.size()) moveItems(w, others[c - M_MOVE], {id});
}
static void trayMenu() {
    POINT p; GetCursorPos(&p);
    HMENU m = CreatePopupMenu();
    add(m, M_MAIN, L"Open " APP_NAME); SetMenuDefaultItem(m, M_MAIN, FALSE);
    if (!g_wallets.empty()) { add(m, M_SHOW, L"Bring wallets to the front"); add(m, M_FIND, L"Search programs\x2026"); }
    add(m, M_NEW, L"New wallet\x2026");
    if (!g_wallets.empty()) sep(m);
    for (size_t i = 0; i < g_wallets.size() && i < 30; ++i) add(m, M_LIST + (UINT)i, amp(g_wallets[i]->name));
    sep(m);
    add(m, M_SETTINGS, L"Settings\x2026");
    add(m, M_QUIT, L"Quit " APP_NAME);
    int c = track(m, p, g_main);
    if (c == M_SHOW) peekWallets();
    else if (c >= M_LIST && c < M_LIST + (int)g_wallets.size()) openWallet(g_wallets[c - M_LIST]->id);
    else settingsCommand(c);
}
static void tray(DWORD op) {
    NOTIFYICONDATAW n{};
    n.cbSize = sizeof n; n.hWnd = g_main; n.uID = 1;
    n.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    n.uCallbackMessage = WM_APP_TRAY;
    n.hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
    wcscpy(n.szTip, APP_NAME);
    Shell_NotifyIconW(op, &n);
    if (op == NIM_ADD) { n.uVersion = NOTIFYICON_VERSION_4; Shell_NotifyIconW(NIM_SETVERSION, &n); }
}

// ---- main window (hidden) ------------------------------------------------
static LRESULT CALLBACK mainProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == msgTaskbar && msgTaskbar) { tray(NIM_ADD); showingDesktop = false; sendToDesktop(probe); refreshCell(); layoutTiles(); applyZOrder(); return 0; } // Explorer restarted
    if (m == msgShow && msgShow) { openMain(Page::Programs); return 0; } // started again from the Start menu
    if (m == msgQuit && msgQuit) { DestroyWindow(h); return 0; }
    switch (m) {
    case WM_APP_TRAY:
        if (LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT) openMain(Page::Programs);
        else if (LOWORD(lp) == WM_CONTEXTMENU) trayMenu();
        return 0;
    case WM_HOTKEY: quickSearch(); return 0;
    case WM_APP_ICON: {
        std::unique_ptr<IconResult> r((IconResult*)lp);
        iconStore(r->key, r->img);
        if (r->key.rfind(L"p:", 0) == 0) { pickerIcon(); return 0; }
        for (auto& w : g_wallets) for (auto& i : w->items) if (i.id == r->key) { SetTimer(h, 4, 40, nullptr); return 0; }
        iconForget(r->key);
        return 0;
    }
    case WM_APP_PROGRAMS: pickerPrograms((std::vector<Program>*)lp); return 0;
    case WM_APP_AFTERDROP: afterDrop((AfterDrop*)lp); return 0;
    case WM_APP_LAUNCHFAIL: {
        std::unique_ptr<LaunchFail> f((LaunchFail*)lp);
        bool gone = f->error == ERROR_FILE_NOT_FOUND || f->error == ERROR_PATH_NOT_FOUND || f->error == ERROR_BAD_PATHNAME;
        wchar_t why[300] = L"";
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, f->error, 0, why, 300, nullptr);
        auto t = gone ? std::wstring(L"It may have been moved or uninstalled. You can remove it here and add it again.") : L"Windows said: " + std::wstring(why);
        if (askChoice(L"\x201C" + f->name + L"\x201D didn\x2019t open", t, {L"OK", L"Remove from wallet"}, 0, L"", nullptr) == 1)
            if (auto w = findWallet(f->walletId)) removeItem(w, f->itemId);
        return 0;
    }
    case WM_TIMER:
        if (wp == 2) { checkDesktop(); healTiles(); }
        else if (wp == 3) { KillTimer(h, 3); checkDesktop(); if (refreshCell()) layoutTiles(); }
        else if (wp == 4) { KillTimer(h, 4); for (auto& w : g_wallets) refreshWallet(w->id); lookChangedOutside(); }
        else if (wp == 6) { KillTimer(h, 6); saveStore(); }
        else if (wp == 5) { KillTimer(h, 5); refreshCell(); closePanels(); layoutTiles(); applyZOrder(); }
        return 0;
    case WM_SETTINGCHANGE:
        if (lp && !lstrcmpiW((LPCWSTR)lp, L"ImmersiveColorSet")) { refreshTheme(); layoutTiles(); if (panelOpen()) closePanels(); }
        if (wp == SPI_SETWORKAREA) SetTimer(h, 5, 300, nullptr);
        return 0;
    case WM_DISPLAYCHANGE: SetTimer(h, 5, 600, nullptr); return 0; // screens plugged in or out
    case WM_ENDSESSION: if (wp) saveStore(); return 0;
    case WM_CLOSE: DestroyWindow(h); return 0;
    case WM_DESTROY: if (!g_wallets.empty()) saveStore(); emptyTrash(0); UnregisterHotKey(h, 1); tray(NIM_DELETE); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, wp, lp);
}

static void darkMenus() { // menus follow the Windows dark setting (1903 and later)
    typedef LONG(WINAPI * V)(OSVERSIONINFOW*);
    auto v = (V)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW o{};
    o.dwOSVersionInfoSize = sizeof o;
    if (!v || v(&o) != 0 || o.dwMajorVersion < 10 || o.dwBuildNumber < 18362) return;
    if (HMODULE u = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        typedef int(WINAPI * P)(int);
        if (auto f = (P)(void*)GetProcAddress(u, MAKEINTRESOURCEA(135))) f(1);
    }
}

// AppWallet.exe --report file: writes what the app sees on this PC, for tests and for finding problems
static void report(const std::wstring& file) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    refreshCell();
    SIZE c = iconSpacing();
    std::wstring o = L"version " APP_VERSION L"\r\nspacing " + std::to_wstring(c.cx) + L" " + std::to_wstring(c.cy) + L"\r\n";
    for (auto& r : shellx::desktopIcons()) o += L"icon " + std::to_wstring((int)r.l) + L" " + std::to_wstring((int)r.t) + L" " + std::to_wstring((int)r.w()) + L"\r\n";
    for (auto& f : shellx::listFolders()) o += L"folder " + f.name + L" = " + f.target + L"\r\n";
    o += L"programs " + std::to_wstring(shellx::listPrograms().size()) + L"\r\n";
    std::string b(WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), nullptr, 0, nullptr, nullptr), 0);
    WideCharToMultiByte(CP_UTF8, 0, o.data(), (int)o.size(), b.data(), (int)b.size(), nullptr, nullptr);
    HANDLE f = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD n = 0;
    if (f != INVALID_HANDLE_VALUE) { WriteFile(f, b.data(), (DWORD)b.size(), &n, nullptr); CloseHandle(f); }
    CoUninitialize();
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR cmd, int) {
    g_inst = inst;
    msgTaskbar = RegisterWindowMessageW(L"TaskbarCreated");
    msgShow = RegisterWindowMessageW(L"AppWallet.Show");
    msgQuit = RegisterWindowMessageW(L"AppWallet.Quit");
    bool quit = wcsstr(cmd, L"--quit") != nullptr, autostart = wcsstr(cmd, L"--autostart") != nullptr;
    if (auto r = wcsstr(cmd, L"--report ")) { report(r + 9); return 0; }
    HANDLE one = CreateMutexW(nullptr, FALSE, L"Local\\AppWallet.Running");
    if (GetLastError() == ERROR_ALREADY_EXISTS || quit) {
        HWND o = FindWindowW(L"AppWalletMain", nullptr);
        if (o) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(o, quit ? msgQuit : msgShow, 0, 0);
            if (quit) for (int i = 0; i < 50 && IsWindow(o); ++i) Sleep(100);
        }
        return 0;
    }
    SetCurrentProcessExplicitAppUserModelID(APP_ID);
    if (FAILED(OleInitialize(nullptr))) return 1;
    INITCOMMONCONTROLSEX ic{sizeof ic, ICC_STANDARD_CLASSES | ICC_BAR_CLASSES};
    InitCommonControlsEx(&ic);
    if (!gfx::init()) { MessageBoxW(nullptr, L"App Wallet could not start the Windows drawing system (Direct2D).", APP_NAME, MB_ICONERROR); return 1; }
    refreshTheme();
    darkMenus();

    WNDCLASSEXW c{sizeof c};
    c.lpfnWndProc = mainProc; c.hInstance = inst; c.lpszClassName = L"AppWalletMain";
    c.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    RegisterClassExW(&c);
    c.lpfnWndProc = DefWindowProcW; c.lpszClassName = L"AppWalletProbe";
    RegisterClassExW(&c);
    g_main = CreateWindowExW(WS_EX_TOOLWINDOW, L"AppWalletMain", APP_NAME, WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    probe = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"AppWalletProbe", L"", WS_POPUP | WS_DISABLED, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    sendToDesktop(probe);

    iconWorkerStart();
    loadStore();
    refreshCell();
    for (auto& w : g_wallets) requestIcons(*w);
    rebuildTiles();
    tray(NIM_ADD);
    hook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, onForeground, 0, 0, WINEVENT_OUTOFCONTEXT);
    SetTimer(g_main, 2, 800, nullptr);
    takeKeys();
    if (!autostart) { if (g_wallets.empty()) newWallet(); else openMain(Page::Programs); } // started by the person: show the window

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }

    if (hook) UnhookWinEvent(hook);
    iconWorkerStop();
    gfx::shutdown();
    OleUninitialize();
    CloseHandle(one);
    return 0;
}
