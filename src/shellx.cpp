// Everything that talks to Windows Explorer: shortcuts, icons, starting programs, the program list
#include "common.h"
#include <propkey.h>
#include <propvarutil.h>
#include <process.h>
#include <commoncontrols.h>
#include <exdisp.h>
#include <servprov.h>

static const PROPERTYKEY kLinkTarget = {{0xB9B4B3FC, 0x2B51, 0x4A42, {0xB5, 0xD8, 0x32, 0x41, 0x46, 0xAF, 0xCF, 0x25}}, 2}; // System.Link.TargetParsingPath
static std::wstring lower(std::wstring s) { CharLowerBuffW(s.data(), (DWORD)s.size()); return s; }
static std::wstring extOf(const std::wstring& p) { return lower(PathFindExtensionW(p.c_str())); }
static std::wstring dirOf(const std::wstring& p) { auto i = p.find_last_of(L"\\/"); return i == std::wstring::npos ? L"" : p.substr(0, i); }
static std::wstring stemOf(const std::wstring& p) {
    std::wstring f = PathFindFileNameW(p.c_str());
    auto i = f.find_last_of(L'.');
    return i == std::wstring::npos || i == 0 ? f : f.substr(0, i);
}
static bool exists(const std::wstring& p) { return !p.empty() && GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
static std::wstring known(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr; std::wstring s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) s = p;
    CoTaskMemFree(p);
    return s;
}
static bool isShortcut(const std::wstring& p) { auto e = extOf(p); return e == L".lnk" || e == L".url" || e == L".appref-ms"; }
static std::wstring copyPath(const Item& it) { return it.copy.empty() ? L"" : shortcutsDir() + L"\\" + it.copy; }

static std::wstring linkTarget(const std::wstring& lnk) {
    Com<IShellLinkW> sl; Com<IPersistFile> pf;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IShellLinkW), sl.putv()))) return L"";
    if (FAILED(sl->QueryInterface(__uuidof(IPersistFile), pf.putv())) || FAILED(pf->Load(lnk.c_str(), STGM_READ))) return L"";
    wchar_t b[MAX_PATH * 4] = L"";
    sl->GetPath(b, ARRAYSIZE(b), nullptr, 0);
    return b;
}
// what a shortcut really starts, so the same program isn't added twice from two shortcuts
static std::wstring startsWhat(const std::wstring& p) {
    if (extOf(p) == L".exe") return lower(p) + L"|";
    if (extOf(p) != L".lnk") return L"";
    Com<IShellLinkW> sl; Com<IPersistFile> pf;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IShellLinkW), sl.putv())) ||
        FAILED(sl->QueryInterface(__uuidof(IPersistFile), pf.putv())) || FAILED(pf->Load(p.c_str(), STGM_READ))) return L"";
    wchar_t b[MAX_PATH * 4] = L"", a[1024] = L"";
    sl->GetPath(b, ARRAYSIZE(b), nullptr, 0);
    sl->GetArguments(a, ARRAYSIZE(a));
    return *b ? lower(b) + L"|" + lower(a) : L"";
}
static std::wstring exeTitle(const std::wstring& exe) {
    DWORD h = 0, n = GetFileVersionInfoSizeW(exe.c_str(), &h);
    if (!n) return L"";
    std::vector<BYTE> b(n);
    if (!GetFileVersionInfoW(exe.c_str(), 0, n, b.data())) return L"";
    struct { WORD l, c; }* tr = nullptr;
    UINT tl = 0;
    if (!VerQueryValueW(b.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &tl) || tl < 4) return L"";
    wchar_t q[80];
    swprintf(q, 80, L"\\StringFileInfo\\%04x%04x\\FileDescription", tr->l, tr->c);
    wchar_t* s = nullptr; UINT sl = 0;
    if (!VerQueryValueW(b.data(), q, (void**)&s, &sl) || !s || !sl) return L"";
    std::wstring r(s);
    while (!r.empty() && r.back() == ' ') r.pop_back();
    return r.size() > 60 ? L"" : r;
}
static std::wstring cleanName(std::wstring n) {
    for (auto suf : {L".lnk", L".url", L".appref-ms", L" - Shortcut"}) {
        size_t k = wcslen(suf);
        if (n.size() > k && lower(n.substr(n.size() - k)) == lower(suf)) n.resize(n.size() - k);
    }
    return n;
}
static std::wstring displayName(IShellItem* si, SIGDN d) {
    PWSTR p = nullptr; std::wstring s;
    if (SUCCEEDED(si->GetDisplayName(d, &p)) && p) s = p;
    CoTaskMemFree(p);
    return s;
}

namespace shellx {
bool same(const Item& a, const Item& b) {
    if (!StrCmpIW(a.target.c_str(), b.target.c_str())) return true;
    if (a.shell || b.shell) return false;
    auto f = [](const Item& i) { return startsWhat(i.copy.empty() ? i.target : copyPath(i)); };
    std::wstring x = f(a);
    return !x.empty() && x == f(b);
}
bool fromPath(const std::wstring& path, Added& out) {
    if (!exists(path)) return false;
    out = {};
    Item& it = out.item;
    it.id = newId();
    it.target = path;
    if (isShortcut(path)) {
        it.name = cleanName(PathFindFileNameW(path.c_str()));
        std::wstring c = it.id + extOf(path);
        // keep our own copy, so the wallet still works when the desktop icon is deleted
        if (CopyFileW(path.c_str(), (shortcutsDir() + L"\\" + c).c_str(), FALSE)) {
            SetFileAttributesW((shortcutsDir() + L"\\" + c).c_str(), FILE_ATTRIBUTE_NORMAL);
            it.copy = c;
        }
        auto d = lower(dirOf(path));
        if (!it.copy.empty() && (d == lower(known(FOLDERID_Desktop)) || d == lower(known(FOLDERID_PublicDesktop)))) out.desktopFile = path;
    } else if (GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_DIRECTORY) {
        it.folder = true;
        it.name = PathFindFileNameW(path.c_str());
        SHFILEINFOW fi{}; // a drive's name, such as "Data (D:)"
        if (PathIsRootW(path.c_str()) && SHGetFileInfoW(path.c_str(), 0, &fi, sizeof fi, SHGFI_DISPLAYNAME) && *fi.szDisplayName) it.name = fi.szDisplayName;
        if (it.name.empty()) it.name = path;
    } else if (extOf(path) == L".exe") {
        it.name = exeTitle(path);
        if (it.name.empty()) it.name = stemOf(path);
    } else it.name = stemOf(path);
    return true;
}
bool fromProgram(const Program& p, Added& out) {
    if (!p.shell) {
        if (!fromPath(p.target, out)) return false;
        out.item.name = p.name;
        out.desktopFile.clear();
        return true;
    }
    out = {};
    out.item.id = newId();
    out.item.name = p.name;
    out.item.target = p.target;
    out.item.shell = true;
    return true;
}
bool acceptable(IDataObject* d) {
    FORMATETC f{(CLIPFORMAT)RegisterClipboardFormatW(CFSTR_SHELLIDLIST), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    if (d->QueryGetData(&f) == S_OK) return true;
    f.cfFormat = CF_HDROP;
    return d->QueryGetData(&f) == S_OK;
}
std::vector<Added> fromDataObject(IDataObject* d) {
    std::vector<Added> r;
    Com<IShellItemArray> arr;
    if (SUCCEEDED(SHCreateShellItemArrayFromDataObject(d, __uuidof(IShellItemArray), arr.putv())) && arr) {
        DWORD n = 0;
        arr->GetCount(&n);
        for (DWORD i = 0; i < n && i < 200; ++i) {
            Com<IShellItem> si;
            if (FAILED(arr->GetItemAt(i, si.put()))) continue;
            Added a;
            std::wstring p = displayName(si.get(), SIGDN_FILESYSPATH);
            if (!p.empty()) { if (fromPath(p, a)) r.push_back(a); continue; }
            Program pr{displayName(si.get(), SIGDN_NORMALDISPLAY), displayName(si.get(), SIGDN_DESKTOPABSOLUTEPARSING), true};
            if (!pr.target.empty() && fromProgram(pr, a)) r.push_back(a);
        }
        if (!r.empty()) return r;
    }
    FORMATETC f{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM m{};
    if (SUCCEEDED(d->GetData(&f, &m))) {
        HDROP h = (HDROP)GlobalLock(m.hGlobal);
        UINT n = h ? DragQueryFileW(h, ~0u, nullptr, 0) : 0;
        for (UINT i = 0; i < n && i < 200; ++i) {
            std::wstring p(DragQueryFileW(h, i, nullptr, 0), 0);
            DragQueryFileW(h, i, p.data(), (UINT)p.size() + 1);
            Added a;
            if (fromPath(p, a)) r.push_back(a);
        }
        GlobalUnlock(m.hGlobal);
        ReleaseStgMedium(&m);
    }
    return r;
}

// ---- starting programs ---------------------------------------------------
struct LaunchJob { Item it; bool admin; std::wstring wallet; };
static unsigned __stdcall launchThread(void* p) {
    std::unique_ptr<LaunchJob> j((LaunchJob*)p);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SHELLEXECUTEINFOW e{sizeof e};
    e.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI | SEE_MASK_FLAG_LOG_USAGE;
    e.nShow = SW_SHOWNORMAL;
    e.lpVerb = j->admin ? L"runas" : nullptr;
    std::wstring file = j->it.target, dir;
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (j->it.shell) {
        if (SUCCEEDED(SHParseDisplayName(file.c_str(), nullptr, &pidl, 0, nullptr)) && pidl) {
            e.fMask |= SEE_MASK_INVOKEIDLIST;
            e.lpIDList = pidl;
        } else e.lpFile = file.c_str();
    } else {
        // the original shortcut is best (programs update it); our copy is the fallback
        if (!exists(file) && !j->it.copy.empty()) file = copyPath(j->it);
        if (!isShortcut(file)) dir = dirOf(file);
        e.lpFile = file.c_str();
        if (!dir.empty()) e.lpDirectory = dir.c_str();
    }
    DWORD err = ShellExecuteExW(&e) ? 0 : GetLastError();
    if (err && j->it.shell && err != ERROR_CANCELLED && !j->admin) { // second way in for Store apps
        std::wstring a = file.rfind(L"shell:", 0) == 0 ? file : L"shell:" + file;
        if ((INT_PTR)ShellExecuteW(nullptr, nullptr, L"explorer.exe", a.c_str(), nullptr, SW_SHOWNORMAL) > 32) err = 0;
    }
    if (pidl) CoTaskMemFree(pidl);
    if (err && err != ERROR_CANCELLED) PostMessageW(g_main, WM_APP_LAUNCHFAIL, 0, (LPARAM) new LaunchFail{j->wallet, j->it.id, j->it.name, err});
    CoUninitialize();
    return 0;
}
void launch(const Item& it, bool admin, const std::wstring& wallet) {
    AllowSetForegroundWindow(ASFW_ANY);
    auto t = (HANDLE)_beginthreadex(nullptr, 0, launchThread, new LaunchJob{it, admin, wallet}, 0, nullptr);
    if (t) CloseHandle(t);
}
void openLocation(const Item& it) {
    std::wstring p;
    if (it.shell) {
        Com<IShellItem2> si; PWSTR s = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(it.target.c_str(), nullptr, __uuidof(IShellItem2), si.putv())) &&
            SUCCEEDED(si->GetString(kLinkTarget, &s)) && s) p = s;
        CoTaskMemFree(s);
    } else {
        p = exists(it.target) ? it.target : copyPath(it);
        if (extOf(p) == L".lnk") { auto t = linkTarget(p); if (exists(t)) p = t; }
    }
    PIDLIST_ABSOLUTE id = nullptr;
    if (exists(p) && SUCCEEDED(SHParseDisplayName(p.c_str(), nullptr, &id, 0, nullptr)) && id) {
        SHOpenFolderAndSelectItems(id, 0, nullptr, 0);
        CoTaskMemFree(id);
        return;
    }
    askChoice(L"This program has no folder to show", L"\x201C" + it.name + L"\x201D is a Store app or its file is no longer on this PC.", {L"OK"}, 0, L"", nullptr);
}
bool putOnDesktop(const Item& it) {
    std::wstring base = it.name, d = known(FOLDERID_Desktop);
    for (auto& c : base) if (wcschr(L"\\/:*?\"<>|", c) || c < 32) c = ' ';
    std::wstring src = !it.shell && isShortcut(it.target) && exists(it.target) ? it.target : copyPath(it);
    std::wstring ext = src.empty() ? L".lnk" : extOf(src), out = d + L"\\" + base + ext;
    for (int i = 2; exists(out); ++i) out = d + L"\\" + base + L" (" + std::to_wstring(i) + L")" + ext;
    bool ok = false;
    if (!src.empty()) ok = CopyFileW(src.c_str(), out.c_str(), TRUE);
    else {
        Com<IShellLinkW> sl; Com<IPersistFile> pf;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IShellLinkW), sl.putv()))) return false;
        if (it.shell) {
            PIDLIST_ABSOLUTE id = nullptr;
            if (FAILED(SHParseDisplayName(it.target.c_str(), nullptr, &id, 0, nullptr)) || !id) return false;
            sl->SetIDList(id);
            CoTaskMemFree(id);
        } else {
            sl->SetPath(it.target.c_str());
            if (!(GetFileAttributesW(it.target.c_str()) & FILE_ATTRIBUTE_DIRECTORY)) sl->SetWorkingDirectory(dirOf(it.target).c_str());
        }
        ok = SUCCEEDED(sl->QueryInterface(__uuidof(IPersistFile), pf.putv())) && SUCCEEDED(pf->Save(out.c_str(), TRUE));
    }
    if (ok) SHChangeNotify(SHCNE_CREATE, SHCNF_PATHW, out.c_str(), nullptr);
    return ok;
}
bool recycle(const std::vector<std::wstring>& files) {
    std::wstring l;
    for (auto& f : files) { l += f; l += L'\0'; }
    if (l.empty()) return true;
    l += L'\0';
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = l.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING;
    return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted;
}
void dropCopy(const Item& it) { if (!it.copy.empty()) DeleteFileW(copyPath(it).c_str()); }

// ---- icons ---------------------------------------------------------------
static ImagePtr fromBitmap(HBITMAP hb) {
    BITMAP b{};
    if (!hb || !GetObjectW(hb, sizeof b, &b) || b.bmWidth <= 0) return nullptr;
    auto m = std::make_shared<Image>();
    m->w = b.bmWidth; m->h = abs(b.bmHeight);
    m->px.resize((size_t)m->w * m->h);
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), m->w, -m->h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    HDC dc = GetDC(nullptr);
    int ok = GetDIBits(dc, hb, 0, m->h, m->px.data(), &bi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, dc);
    if (!ok) return nullptr;
    bool any = false, straight = false;
    for (auto p : m->px) {
        uint32_t a = p >> 24;
        if (a) any = true;
        if ((p & 255) > a || (p >> 8 & 255) > a || (p >> 16 & 255) > a) straight = true;
    }
    if (!any) { for (auto& p : m->px) p |= 0xFF000000; return m; }
    if (straight) for (auto& p : m->px) {
        uint32_t a = p >> 24, r = 0;
        for (int c = 0; c < 24; c += 8) r |= ((p >> c & 255) * a + 127) / 255 << c;
        p = r | a << 24;
    }
    return m;
}
static ImagePtr fromIcon(HICON ic) {
    if (!ic) return nullptr;
    ICONINFO ii{};
    if (!GetIconInfo(ic, &ii)) return nullptr;
    BITMAP b{};
    GetObjectW(ii.hbmColor ? ii.hbmColor : ii.hbmMask, sizeof b, &b);
    int n = b.bmWidth;
    ImagePtr m = ii.hbmColor ? fromBitmap(ii.hbmColor) : nullptr;
    bool alpha = false;
    if (m && b.bmBitsPixel == 32) for (auto p : m->px) if (p >> 24 != 255) { alpha = true; break; }
    if (!alpha && n > 0) { // old icon without transparency: draw it on black and on white and compare
        Surface s1, s2;
        s1.ensure(n, n); s2.ensure(n, n);
        memset(s1.bits, 0, n * n * 4); memset(s2.bits, 255, n * n * 4);
        DrawIconEx(s1.dc, 0, 0, ic, n, n, 0, nullptr, DI_NORMAL);
        DrawIconEx(s2.dc, 0, 0, ic, n, n, 0, nullptr, DI_NORMAL);
        GdiFlush();
        m = std::make_shared<Image>();
        m->w = m->h = n; m->px.resize((size_t)n * n);
        auto a = (uint32_t*)s1.bits, w = (uint32_t*)s2.bits;
        for (int i = 0; i < n * n; ++i) {
            int al = 255 - std::max(0, (int)(w[i] >> 8 & 255) - (int)(a[i] >> 8 & 255));
            m->px[i] = al ? (a[i] & 0xFFFFFF) | (uint32_t)al << 24 : 0;
        }
    }
    DeleteObject(ii.hbmColor); DeleteObject(ii.hbmMask);
    return m;
}
static ImagePtr square(ImagePtr m) { // centre non-square pictures
    if (!m || m->w == m->h) return m;
    int n = std::max(m->w, m->h);
    auto o = std::make_shared<Image>();
    o->w = o->h = n; o->px.assign((size_t)n * n, 0);
    int ox = (n - m->w) / 2, oy = (n - m->h) / 2;
    for (int y = 0; y < m->h; ++y) memcpy(&o->px[(size_t)(y + oy) * n + ox], &m->px[(size_t)y * m->w], m->w * 4);
    return o;
}
// Programs that only have a small icon get it back drawn tiny in the middle of a large picture, sometimes inside a thin frame
static bool tinyInside(const Image& m) {
    if (m.w < 200) return false;
    int l = m.w, r = -1, t = m.h, b = -1, e = m.w / 20; // e: the border, where the frame is
    for (int y = e; y < m.h - e; ++y) for (int x = e; x < m.w - e; ++x) if (m.px[(size_t)y * m.w + x] >> 24 > 70) {
        l = std::min(l, x); r = std::max(r, x); t = std::min(t, y); b = std::max(b, y);
    }
    return r >= 0 && std::max(r - l, b - t) + 1 <= m.w * 5 / 16;
}
static ImagePtr factoryIcon(IShellItem* si, int n) {
    Com<IShellItemImageFactory> f;
    if (FAILED(si->QueryInterface(__uuidof(IShellItemImageFactory), f.putv()))) return nullptr;
    HBITMAP hb = nullptr;
    if (FAILED(f->GetImage({n, n}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hb)) || !hb) return nullptr;
    auto m = fromBitmap(hb);
    DeleteObject(hb);
    return square(m);
}
static ImagePtr extractAt(const std::wstring& file, int idx, int n) {
    HICON ic = nullptr; UINT id = 0;
    if (PrivateExtractIconsW(file.c_str(), idx, n, n, &ic, &id, 1, 0) < 1 || !ic) return nullptr;
    auto m = fromIcon(ic);
    DestroyIcon(ic);
    return m;
}
ImagePtr loadIcon(const std::wstring& target, bool shell, const std::wstring& copy, const std::wstring& own) {
    if (auto k = own.rfind(L'|'); k != std::wstring::npos) {
        wchar_t x[MAX_PATH * 2] = L"";
        ExpandEnvironmentStringsW(own.substr(0, k).c_str(), x, ARRAYSIZE(x));
        for (int n : {256, 48}) if (auto m = extractAt(x, _wtoi(own.c_str() + k + 1), n)) return m;
    }
    std::wstring p = target;
    if (!shell && !exists(p) && !copy.empty()) p = shortcutsDir() + L"\\" + copy;
    Com<IShellItem> si;
    if (SUCCEEDED(SHCreateItemFromParsingName(p.c_str(), nullptr, __uuidof(IShellItem), si.putv())) && si) {
        auto m = factoryIcon(si.get(), 256);
        if (m && tinyInside(*m)) { auto s = factoryIcon(si.get(), 48); if (s) m = s; }
        if (m && m->w >= 32) return m;
    }
    if (shell) return nullptr;
    if (extOf(p) == L".lnk") {
        Com<IShellLinkW> sl; Com<IPersistFile> pf;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IShellLinkW), sl.putv())) &&
            SUCCEEDED(sl->QueryInterface(__uuidof(IPersistFile), pf.putv())) && SUCCEEDED(pf->Load(p.c_str(), STGM_READ))) {
            wchar_t b[MAX_PATH * 2] = L"", x[MAX_PATH * 2]; int idx = 0;
            sl->GetIconLocation(b, ARRAYSIZE(b), &idx);
            if (!*b) { sl->GetPath(b, ARRAYSIZE(b), nullptr, 0); idx = 0; }
            ExpandEnvironmentStringsW(b, x, ARRAYSIZE(x));
            for (int n : {256, 48}) if (auto m = extractAt(x, idx, n)) return m;
        }
    } else if (extOf(p) == L".exe") for (int n : {256, 48}) if (auto m = extractAt(p, 0, n)) return m;
    SHFILEINFOW fi{};
    if (SHGetFileInfoW(p.c_str(), 0, &fi, sizeof fi, SHGFI_ICON | SHGFI_LARGEICON) && fi.hIcon) {
        auto m = fromIcon(fi.hIcon);
        DestroyIcon(fi.hIcon);
        return m;
    }
    return nullptr;
}

// ---- list of installed programs ------------------------------------------
static void scanMenu(const std::wstring& dir, std::map<std::wstring, Program>& out, int depth) {
    if (depth > 6) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = fd.cFileName, p = dir + L"\\" + n;
        if (n == L"." || n == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { scanMenu(p, out, depth + 1); continue; }
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN || extOf(n) != L".lnk") continue;
        SHFILEINFOW fi{};
        std::wstring name = SHGetFileInfoW(p.c_str(), 0, &fi, sizeof fi, SHGFI_DISPLAYNAME) && *fi.szDisplayName ? cleanName(fi.szDisplayName) : cleanName(n);
        std::wstring ln = lower(name), te = extOf(linkTarget(p));
        if (ln.find(L"uninstall") != std::wstring::npos) continue;
        bool doc = false; // manuals and web links that installers leave in the Start menu
        for (auto e : {L".chm", L".pdf", L".txt", L".rtf", L".htm", L".html", L".url", L".hlp"}) if (te == e) doc = true;
        if (!doc) out.emplace(ln, Program{name, p, false});
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}
std::vector<Program> listPrograms() {
    std::map<std::wstring, Program> m;
    scanMenu(known(FOLDERID_Programs), m, 0);
    scanMenu(known(FOLDERID_CommonPrograms), m, 0);
    // Store apps, and anything else that shows under "All apps"
    Com<IShellItem> folder; Com<IEnumShellItems> en;
    if (SUCCEEDED(SHCreateItemFromParsingName(L"shell:AppsFolder", nullptr, __uuidof(IShellItem), folder.putv())) && folder &&
        SUCCEEDED(folder->BindToHandler(nullptr, BHID_EnumItems, __uuidof(IEnumShellItems), en.putv())) && en) {
        Com<IShellItem> si;
        while (en->Next(1, si.put(), nullptr) == S_OK && m.size() < 5000) {
            std::wstring name = displayName(si.get(), SIGDN_NORMALDISPLAY), id = displayName(si.get(), SIGDN_PARENTRELATIVEPARSING), ln = lower(name);
            if (name.empty() || id.empty() || ln.find(L"uninstall") != std::wstring::npos || lower(id).rfind(L"http", 0) == 0) continue;
            auto e = extOf(id);
            if (e == L".chm" || e == L".pdf" || e == L".txt" || e == L".url" || e == L".htm" || e == L".html") continue;
            m.emplace(ln, Program{name, L"shell:AppsFolder\\" + id, true});
        }
    }
    std::vector<Program> v;
    for (auto& p : m) if (p.second.name != APP_NAME) v.push_back(p.second);
    std::sort(v.begin(), v.end(), [](const Program& a, const Program& b) { return StrCmpLogicalW(a.name.c_str(), b.name.c_str()) < 0; });
    return v;
}
static void addFolder(std::vector<Program>& v, std::set<std::wstring>& had, const std::wstring& path, std::wstring name = L"") {
    if (path.empty() || !had.insert(lower(path)).second || !(GetFileAttributesW(path.c_str()) & FILE_ATTRIBUTE_DIRECTORY) || !exists(path)) return;
    SHFILEINFOW fi{};
    if (name.empty() && SHGetFileInfoW(path.c_str(), 0, &fi, sizeof fi, SHGFI_DISPLAYNAME)) name = fi.szDisplayName;
    v.push_back({name.empty() ? path : name, path, false, path});
}
std::vector<Program> listFolders() {
    std::vector<Program> v;
    std::set<std::wstring> had;
    for (auto id : {&FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads, &FOLDERID_Pictures, &FOLDERID_Music, &FOLDERID_Videos, &FOLDERID_OneDrive, &FOLDERID_Profile}) addFolder(v, had, known(*id));
    // folders pinned to Quick access, and the ones used often
    Com<IShellItem> q; Com<IEnumShellItems> en;
    if (SUCCEEDED(SHCreateItemFromParsingName(L"shell:::{679f85cb-0220-4080-b29b-5540cc05aab6}", nullptr, __uuidof(IShellItem), q.putv())) && q &&
        SUCCEEDED(q->BindToHandler(nullptr, BHID_EnumItems, __uuidof(IEnumShellItems), en.putv())) && en) {
        Com<IShellItem> si;
        for (int i = 0; i < 200 && en->Next(1, si.put(), nullptr) == S_OK; ++i) {
            SFGAOF a = 0;
            si->GetAttributes(SFGAO_FOLDER | SFGAO_STREAM, &a);
            if (a & SFGAO_FOLDER && !(a & SFGAO_STREAM)) addFolder(v, had, displayName(si.get(), SIGDN_FILESYSPATH), displayName(si.get(), SIGDN_NORMALDISPLAY));
        }
    }
    DWORD d = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) if (d >> i & 1) {
        std::wstring r = std::wstring(1, L'A' + i) + L":\\";
        UINT t = GetDriveTypeW(r.c_str());
        if (t == DRIVE_FIXED || t == DRIVE_REMOVABLE || t == DRIVE_REMOTE) addFolder(v, had, r);
    }
    static const struct { const wchar_t *name, *id; } sh[] = {{L"This PC", L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}"}, {L"Network", L"::{F02C1A0D-BE21-4350-88B0-7367FC96EF3C}"},
        {L"Recycle Bin", L"::{645FF040-5081-101B-9F08-00AA002F954E}"}, {L"Control Panel", L"::{26EE0668-A00A-44D7-9371-BEB064C98683}"}};
    for (auto& x : sh) v.push_back({x.name, x.id, true, L"Part of Windows"});
    return v;
}
std::vector<std::wstring> browse(HWND owner, bool folders) {
    std::vector<std::wstring> r;
    Com<IFileOpenDialog> d;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IFileOpenDialog), d.putv()))) return r;
    DWORD o = 0;
    d->GetOptions(&o);
    if (folders) d->SetOptions(o | FOS_ALLOWMULTISELECT | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    else {
        d->SetOptions(o | FOS_ALLOWMULTISELECT | FOS_NODEREFERENCELINKS | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST);
        COMDLG_FILTERSPEC fs[] = {{L"Programs and shortcuts", L"*.exe;*.lnk;*.url;*.bat;*.cmd;*.msc;*.appref-ms"}, {L"All files", L"*.*"}};
        d->SetFileTypes(2, fs);
    }
    d->SetTitle(folders ? L"Choose folders" : L"Choose programs or files");
    d->SetOkButtonLabel(L"Add");
    if (FAILED(d->Show(owner))) return r;
    Com<IShellItemArray> a;
    DWORD n = 0;
    if (SUCCEEDED(d->GetResults(a.put()))) a->GetCount(&n);
    for (DWORD i = 0; i < n; ++i) {
        Com<IShellItem> si;
        if (SUCCEEDED(a->GetItemAt(i, si.put()))) { auto p = displayName(si.get(), SIGDN_FILESYSPATH); if (!p.empty()) r.push_back(p); }
    }
    return r;
}
static std::wstring oneFile(HWND owner, bool save, const std::wstring& name) {
    Com<IFileDialog> d;
    if (FAILED(CoCreateInstance(save ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, __uuidof(IFileDialog), d.putv()))) return L"";
    COMDLG_FILTERSPEC fs[] = {{L"App Wallet backup", L"*.appwallet"}, {L"All files", L"*.*"}};
    d->SetFileTypes(2, fs);
    d->SetDefaultExtension(L"appwallet");
    if (!name.empty()) d->SetFileName(name.c_str());
    Com<IShellItem> si;
    if (FAILED(d->Show(owner)) || FAILED(d->GetResult(si.put()))) return L"";
    return displayName(si.get(), SIGDN_FILESYSPATH);
}
std::wstring browseSave(HWND owner, const std::wstring& name) { return oneFile(owner, true, name); }
std::wstring browseOpen(HWND owner) { return oneFile(owner, false, L""); }
bool pickIcon(HWND owner, Item& it) {
    typedef int(WINAPI * F)(HWND, PWSTR, UINT, int*);
    auto f = (F)(void*)GetProcAddress(GetModuleHandleW(L"shell32.dll"), "PickIconDlg");
    if (!f) f = (F)(void*)GetProcAddress(GetModuleHandleW(L"shell32.dll"), MAKEINTRESOURCEA(62));
    if (!f) return false;
    wchar_t p[MAX_PATH * 2] = L"";
    int idx = 0;
    if (auto k = it.icon.rfind(L'|'); k != std::wstring::npos) { wcsncpy(p, it.icon.substr(0, k).c_str(), MAX_PATH); idx = _wtoi(it.icon.c_str() + k + 1); }
    else {
        std::wstring t = it.folder ? L"" : extOf(it.target) == L".lnk" ? linkTarget(exists(it.target) ? it.target : copyPath(it)) : it.target;
        wcsncpy(p, extOf(t) == L".exe" ? t.c_str() : L"%SystemRoot%\\System32\\imageres.dll", MAX_PATH);
    }
    if (f(owner, p, MAX_PATH, &idx) != 1) return false;
    it.icon = std::wstring(p) + L"|" + std::to_wstring(idx);
    return true;
}

// Where the desktop's icons are, asked from Explorer the documented way
std::vector<RectF> desktopIcons() {
    std::vector<RectF> r;
    Com<IShellWindows> sw; Com<IDispatch> d; Com<IServiceProvider> sp; Com<IShellBrowser> br; Com<IShellView> sv; Com<IFolderView2> fv;
    VARIANT at{}, none{};
    at.vt = VT_I4; at.lVal = CSIDL_DESKTOP;
    long hw = 0;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, __uuidof(IShellWindows), sw.putv())) ||
        sw->FindWindowSW(&at, &none, SWC_DESKTOP, &hw, SWFO_NEEDDISPATCH, d.put()) != S_OK || !d ||
        FAILED(d->QueryInterface(__uuidof(IServiceProvider), sp.putv())) || FAILED(sp->QueryService(SID_STopLevelBrowser, __uuidof(IShellBrowser), br.putv())) ||
        FAILED(br->QueryActiveShellView(sv.put())) || FAILED(sv->QueryInterface(__uuidof(IFolderView2), fv.putv()))) return r;
    HWND view = nullptr;
    sv->GetWindow(&view);
    HWND list = view ? FindWindowExW(view, nullptr, L"SysListView32", nullptr) : nullptr;
    FOLDERVIEWMODE mode; int size = 48, n = 0;
    fv->GetViewModeAndIconSize(&mode, &size);
    fv->ItemCount(SVGIO_ALLVIEW, &n);
    std::vector<POINT> pts;
    for (int i = 0; i < n && i < 400; ++i) {
        PITEMID_CHILD id = nullptr; POINT p{};
        if (FAILED(fv->Item(i, &id)) || !id) continue;
        if (SUCCEEDED(fv->GetItemPosition(id, &p))) { ClientToScreen(list ? list : view, &p); pts.push_back(p); }
        CoTaskMemFree(id);
    }
    // the size comes back for 100 %, the positions in real pixels
    float px = size * scaleOf(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY));
    SIZE c = iconSpacing();
    if (px > c.cx) px = (float)size;
    for (auto& p : pts) r.push_back(rectWH((float)p.x, (float)p.y, px, px));
    return r;
}

// ---- start with Windows --------------------------------------------------
static const wchar_t* RUN = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
bool startsWithWindows() { return RegGetValueW(HKEY_CURRENT_USER, RUN, APP_NAME, RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS; }
void setStartWithWindows(bool on) {
    if (!on) { RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN, APP_NAME); return; }
    wchar_t p[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, p, ARRAYSIZE(p));
    std::wstring v = L"\"" + std::wstring(p) + L"\" --autostart";
    RegSetKeyValueW(HKEY_CURRENT_USER, RUN, APP_NAME, REG_SZ, v.c_str(), (DWORD)(v.size() + 1) * 2);
}
} // namespace shellx

// ---- background icon loader ----------------------------------------------
struct IconJob { std::wstring key, target, copy; bool shell; std::wstring own; };
static std::vector<IconJob> jobs;
static std::set<std::wstring> pending;
static CRITICAL_SECTION cs;
static HANDLE wake, worker;
static volatile bool stop;
static unsigned __stdcall iconThread(void*) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    while (!stop) {
        IconJob j;
        EnterCriticalSection(&cs);
        bool has = !jobs.empty();
        if (has) { j = jobs.back(); jobs.pop_back(); }
        LeaveCriticalSection(&cs);
        if (!has) { WaitForSingleObject(wake, INFINITE); continue; }
        auto m = shellx::loadIcon(j.target, j.shell, j.copy, j.own);
        if (!m) m = std::make_shared<Image>(); // remembered as "no icon"
        EnterCriticalSection(&cs);
        pending.erase(j.key);
        LeaveCriticalSection(&cs);
        if (!stop) PostMessageW(g_main, WM_APP_ICON, 0, (LPARAM) new IconResult{j.key, m});
    }
    CoUninitialize();
    return 0;
}
void iconWorkerStart() {
    InitializeCriticalSection(&cs);
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    worker = (HANDLE)_beginthreadex(nullptr, 0, iconThread, nullptr, 0, nullptr);
}
void iconWorkerStop() { stop = true; SetEvent(wake); WaitForSingleObject(worker, 1500); }
void iconRequest(const std::wstring& key, const std::wstring& target, bool shell, const std::wstring& copy, bool urgent, const std::wstring& own) {
    if (iconReady(key)) return;
    EnterCriticalSection(&cs);
    if (pending.insert(key).second) {
        IconJob j{key, target, copy, shell, own};
        if (urgent) jobs.push_back(j); else jobs.insert(jobs.begin(), j); // the newest visible one is loaded first
        SetEvent(wake);
    }
    LeaveCriticalSection(&cs);
}
