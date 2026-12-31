// App Wallet - shared types and helpers
#pragma once
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WINVER 0x0A00
#define _WIN32_WINNT 0x0A00
#define NTDDI_VERSION 0x0A000006
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <shellapi.h>
#include <commctrl.h>
#include <d2d1.h>
#include <d2d1helper.h>
#include <dwrite.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#define APP_NAME L"App Wallet"
#define APP_VERSION L"1.2.0"
#define APP_ID L"RadyRadwan.AppWallet"

// ---- small COM pointer ---------------------------------------------------
template <class T> class Com {
    T* p = nullptr;
public:
    Com() = default;
    Com(T* q) : p(q) { if (p) p->AddRef(); }
    Com(const Com& o) : p(o.p) { if (p) p->AddRef(); }
    Com(Com&& o) noexcept : p(o.p) { o.p = nullptr; }
    ~Com() { reset(); }
    Com& operator=(const Com& o) { if (this != &o) { if (o.p) o.p->AddRef(); reset(); p = o.p; } return *this; }
    Com& operator=(Com&& o) noexcept { if (this != &o) { reset(); p = o.p; o.p = nullptr; } return *this; }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T* get() const { return p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
    T** put() { reset(); return &p; }
    void** putv() { reset(); return reinterpret_cast<void**>(&p); }
};

// ---- geometry ------------------------------------------------------------
struct RectF {
    float l = 0, t = 0, r = 0, b = 0;
    float w() const { return r - l; }
    float h() const { return b - t; }
    float cx() const { return (l + r) / 2; }
    float cy() const { return (t + b) / 2; }
    bool has(float x, float y) const { return x >= l && x < r && y >= t && y < b; }
    RectF inset(float d) const { return {l + d, t + d, r - d, b - d}; }
    RectF inset(float dx, float dy) const { return {l + dx, t + dy, r - dx, b - dy}; }
    D2D1_RECT_F d2d() const { return D2D1::RectF(l, t, r, b); }
};
inline RectF rectWH(float x, float y, float w, float h) { return {x, y, x + w, y + h}; }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline RectF lerp(const RectF& a, const RectF& b, float t) {
    return {lerp(a.l, b.l, t), lerp(a.t, b.t, t), lerp(a.r, b.r, t), lerp(a.b, b.b, t)};
}
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float smooth(float a, float b, float x) { float t = clampf((x - a) / (b - a), 0, 1); return t * t * (3 - 2 * t); }

// ---- model ---------------------------------------------------------------
struct Item {
    std::wstring id;
    std::wstring name;
    std::wstring target;     // file path, or shell name when shell == true
    std::wstring copy;       // our own copy of a .lnk/.url (file name in the shortcuts folder)
    bool shell = false;      // Store app or other shell object with no file path
    bool fromDesktop = false; // its desktop icon was sent to the Recycle Bin when it was added
    bool folder = false;
    std::wstring icon;       // chosen by the person: "file|number", empty = its own icon
    int uses = 0;            // how often it was started from a wallet
};
struct Look {                // everything about how a closed wallet looks
    uint32_t color = 0x2F5BB7;
    int cellsX = 0, cellsY = 0;    // size in desktop icons (1x1, 2x1 ...); 0 = use w and h
    float w = 92, h = 92;          // own size, at 100 % scale
    float clear = 0;               // transparency: 0 solid ... 1 only the icons are left
    bool clearOutline = true;      // the outline becomes transparent as well
    float outline = 6;             // thickness of the coloured outline
    float corner = .47f;           // 0 square ... 1 round
    int back = 0;                  // background: 0 automatic, 1 light, 2 dark
    bool showName = true;
    int click = 0;                 // a click on an icon of the closed wallet: 0 automatic, 1 starts it, 2 opens the wallet
    float openIcon = 48;           // icon size in the open wallet
};
struct Wallet : Look {
    std::wstring id;
    std::wstring name;
    bool onTop = false;
    int openCols = 0, openRows = 0; // size of the open wallet in icons, 0 = automatic
    Look& look() { return *this; }
    const Look& look() const { return *this; }
    // position: distance (at 100 % scale) of the tile from the nearest edges of its screen
    std::wstring monitor;
    bool fromRight = true, fromBottom = false;
    double dx = 28, dy = 28;
    bool placed = false;
    std::vector<Item> items;
};
using WalletPtr = std::shared_ptr<Wallet>;

struct Settings {
    int theme = 0;           // 0 follow Windows, 1 light, 2 dark
    int desktopIcons = 0;    // after adding a desktop shortcut: 0 ask, 1 remove from desktop, 2 keep
    bool locked = false;     // wallets can't be dragged
    bool snap = true;        // moving and resizing line up with desktop icons and other wallets
    bool ribbon = true;      // tool buttons in the open wallet
    bool closeAfter = true;  // the open wallet closes when a program is started
    int hotkey = 1;          // quick search: 0 off, 1 Ctrl+Alt+Space, 2 Ctrl+Alt+W
};

struct Program {             // one entry of the "installed programs" list
    std::wstring name, target;
    bool shell = false;
    std::wstring note;       // shown under the name, such as a folder's path
};

extern std::vector<WalletPtr> g_wallets;
extern Settings g_settings;
extern HINSTANCE g_inst;
extern HWND g_main;

// store.cpp
std::wstring dataDir();
std::wstring shortcutsDir();
std::wstring newId();
bool loadStore();            // false when nothing has been saved yet
bool saveStore();
WalletPtr findWallet(const std::wstring& id);
Item* findItem(const std::wstring& walletId, const std::wstring& itemId);
bool backupTo(const std::wstring& file);      // everything, shortcuts included, in one file
bool restoreFrom(const std::wstring& file, bool replace);

// ---- images / drawing ----------------------------------------------------
struct Image { int w = 0, h = 0; std::vector<uint32_t> px; }; // premultiplied BGRA
using ImagePtr = std::shared_ptr<Image>;

struct Surface {
    HDC dc = nullptr; HBITMAP bmp = nullptr; HGDIOBJ old = nullptr; int w = 0, h = 0; void* bits = nullptr;
    Surface() = default;
    Surface(const Surface&) = delete;
    Surface& operator=(const Surface&) = delete;
    ~Surface() { drop(); }
    void ensure(int W, int H);
    void drop();
};

struct Theme {
    bool dark;
    uint32_t plate, plateLine, text, dim, window, field, fieldLine, row, rowHot;
};
Theme theme();
Theme themeOf(const Look& w);    // the wallet's own light or dark background
void refreshTheme();

enum class Align { Left, Center };
struct TextStyle { float size = 12; int weight = 400; Align align = Align::Left; int maxLines = 1; };

namespace gfx {
bool init();
void shutdown();
void begin(Surface& s, float scale);
void end();
float scale();
void clear(uint32_t rgb, float a);
void fillRound(const RectF& r, float rad, uint32_t rgb, float a = 1);
void strokeRound(const RectF& r, float rad, uint32_t rgb, float a, float width = 1, bool dashed = false);
void fillRoundGradient(const RectF& r, float rad, uint32_t top, uint32_t bottom, float a = 1);
void fillCircle(float x, float y, float rad, uint32_t rgb, float a = 1);
void strokeCircle(float x, float y, float rad, uint32_t rgb, float a, float width);
void line(float x1, float y1, float x2, float y2, uint32_t rgb, float a, float width);
void ring(const RectF& outer, float r1, const RectF& inner, float r2, uint32_t top, uint32_t bottom, float a);
void shadow(const RectF& r, float rad, float blur, float dy, float a); // only around the shape, never under it
void text(const std::wstring& s, const RectF& box, const TextStyle& st, uint32_t rgb, float a = 1, bool vcenter = false);
void textHalo(const std::wstring& s, const RectF& box, const TextStyle& st, float a = 1);
float textWidth(const std::wstring& s, const TextStyle& st);
bool textTrimmed(const std::wstring& s, float width, const TextStyle& st);
void image(const std::wstring& key, const RectF& r, float a = 1, float cacheSize = 0);
void clip(const RectF& r);
void unclip();
void present(HWND h, Surface& s, POINT pos);  // UpdateLayeredWindow
}
struct Tip {                  // a tooltip that follows what is under the mouse
    HWND h = nullptr; std::wstring text;
    void set(HWND owner, const std::wstring& t, float scale);
    void kill() { if (h) DestroyWindow(h); h = nullptr; text.clear(); }
    ~Tip() { kill(); }
};
enum class Glyph { Programs, Folder, File, Rename, Remove, Sort, Look, Pin, Close, More, Search, Gear, Plus, OpenAll, Undo };
void drawGlyph(Glyph g, float cx, float cy, uint32_t rgb, float a, bool on = false);
uint32_t mix(uint32_t a, uint32_t b, float t);
uint32_t onColor(uint32_t bg); // white or near-black, whichever reads better

// icon cache; loads in the background
bool iconReady(const std::wstring& key);
void iconRequest(const std::wstring& key, const std::wstring& target, bool shell, const std::wstring& copy, bool urgent = false, const std::wstring& own = L"");
void iconForget(const std::wstring& key);
void iconStore(const std::wstring& key, ImagePtr img); // main thread, when loaded
ImagePtr iconGet(const std::wstring& key);
void iconWorkerStart();
void iconWorkerStop();

// ---- shell ---------------------------------------------------------------
namespace shellx {
struct Added { Item item; std::wstring desktopFile; };        // desktopFile: original shortcut on the desktop, if any
bool acceptable(IDataObject* d);
std::vector<Added> fromDataObject(IDataObject* d);
bool fromPath(const std::wstring& path, Added& out);
bool fromProgram(const Program& p, Added& out);
bool same(const Item& a, const Item& b);                      // both start the same program
void launch(const Item& it, bool asAdmin, const std::wstring& walletId);  // in the background
void openLocation(const Item& it);
bool putOnDesktop(const Item& it);
bool recycle(const std::vector<std::wstring>& files);
void dropCopy(const Item& it);
ImagePtr loadIcon(const std::wstring& target, bool shell, const std::wstring& copy, const std::wstring& own = L"");
std::vector<Program> listPrograms();
std::vector<Program> listFolders();
std::vector<std::wstring> browse(HWND owner, bool folders = false);
std::wstring browseSave(HWND owner, const std::wstring& name);
std::wstring browseOpen(HWND owner);
bool pickIcon(HWND owner, Item& it);                          // lets the person choose another icon
std::vector<RectF> desktopIcons();                            // where the desktop's icon pictures are, pixels
bool startsWithWindows();
void setStartWithWindows(bool on);
}

// ---- app-level messages and actions --------------------------------------
enum {
    WM_APP_TRAY = WM_APP + 1,
    WM_APP_ICON,        // lParam: IconResult*
    WM_APP_PROGRAMS,    // lParam: std::vector<Program>*
    WM_APP_LAUNCHFAIL,  // lParam: LaunchFail*
    WM_APP_AFTERDROP,   // lParam: AfterDrop*
    WM_APP_SHOWN,       // a second copy was started
    WM_APP_QUIT,
};
struct IconResult { std::wstring key; ImagePtr img; };
struct LaunchFail { std::wstring walletId, itemId, name; DWORD error; };
struct AfterDrop { std::wstring walletId; std::vector<std::wstring> itemIds, files; };

extern const std::vector<uint32_t> kColors;
struct SizeF2 { float w, h; };
SizeF2 cellSize(int cx, int cy);                    // size of a wallet that takes cx by cy desktop icons
SizeF2 bodySize(const Look& w);
bool refreshCell();                                 // read the desktop's icon spacing; true when it changed

void refreshWallet(const std::wstring& id);         // redraw tile and open panel
void layoutTiles(const std::wstring& first = L"", bool save = false); // place, keep apart and draw every tile; first keeps its place
void rebuildTiles();
void openWallet(const std::wstring& id);
void closePanels();
int addToWallet(WalletPtr w, std::vector<shellx::Added>& add);   // returns how many were new
void requestIcons(const Wallet& w);
void showWalletMenu(WalletPtr w, POINT pt, HWND owner);
void showItemMenu(WalletPtr w, const std::wstring& itemId, POINT pt, HWND owner);
void removeItem(WalletPtr w, const std::wstring& itemId);          // can be undone until the app closes
bool canUndoRemove(const std::wstring& walletId, std::wstring* name = nullptr);
void undoRemove(const std::wstring& walletId);
void moveItems(WalletPtr from, WalletPtr to, const std::vector<std::wstring>& ids);
void startItem(const std::wstring& walletId, const std::wstring& itemId, bool asAdmin = false);
void startAll(WalletPtr w);
void showSortMenu(WalletPtr w, POINT pt, HWND owner);
void addFiles(WalletPtr w, bool folders, HWND owner);
void applySettings();                               // after a change in the settings page
bool hotkeyWorks();
void peekWallets();
bool walletsInFront();                              // desktop is showing, or "show wallets" was used
float scaleOf(HMONITOR m);
void sendToDesktop(HWND h);

// tiles.cpp
RECT tileBodyPx(const std::wstring& id);            // on-screen rectangle of the closed tile
float tileScale(const std::wstring& id);
HMONITOR tileMonitor(const std::wstring& id);
void setTileOpen(const std::wstring& id, bool open);
RectF tileLabel(const RectF& tile);                 // box for the name under a tile
float panelSide(const Look& w);                     // outline thickness of the open wallet
void drawWalletShape(const Look& w, const RectF& frame, float e, const RectF& tile, float hover, bool dropHot, RectF* plateOut);
std::vector<RectF> previewSlots(const Look& w, int items, const RectF& tile); // where the small icons go in a closed wallet
bool clickStarts(const Look& w, const std::vector<RectF>& slots, const RectF& body); // do the icons of the closed wallet start programs?
void healTiles();
void lineUpTiles();                                 // all wallets in neat columns at the right side
SIZE iconSpacing();                                 // pixels
float panelHead();                                  // height of the open wallet's title and ribbon
void applyZOrder();

// panel.cpp
bool panelOpen();
void raisePanels();
bool panelExists(const std::wstring& id);           // open or still closing
bool panelOpenFor(const std::wstring& id);
void panelRefresh(const std::wstring& id);
void panelRemoved(const std::wstring& id);          // offers "Undo" for a few seconds
void panelHold(bool on);                            // keep the panel open while one of our menus is up

// dialogs.cpp
void newWallet();
enum class Page { Programs, Look, Settings };
void openMain(Page page, const std::wstring& walletId = L"", bool all = false); // the program's own window
inline void editLook(const std::wstring& id) { openMain(Page::Look, id, id.empty()); }
void quickSearch();
void lookChangedOutside();                          // a wallet was resized, moved or deleted while the look window is open
void renameItem(WalletPtr w, const std::wstring& itemId);
void pickPrograms(WalletPtr w, bool folders = false);
void pickerPrograms(std::vector<Program>* list);
void pickerIcon();
bool anyDialogOpen();
int askChoice(const std::wstring& title, const std::wstring& text, const std::vector<std::wstring>& buttons,
              int cancelIndex, const std::wstring& check, bool* checked, bool danger = false);

// drop target used by tiles and the open panel
IDropTarget* makeDropTarget(HWND h, std::function<WalletPtr()> wallet, std::function<void(bool)> hot);
