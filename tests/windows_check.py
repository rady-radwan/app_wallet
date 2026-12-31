"""Installs App Wallet on a real Windows desktop, uses it with the mouse and keyboard, and checks the result.

Usage: python windows_check.py App-Wallet-Setup.exe folder-for-screenshots
"""
import ctypes, json, os, subprocess, sys, time
from ctypes import wintypes as wt
from pathlib import Path
from PIL import ImageGrab

u = ctypes.WinDLL("user32")
u.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
u.WindowFromPoint.argtypes = [wt.POINT]; u.WindowFromPoint.restype = wt.HWND
u.GetAncestor.restype = wt.HWND; u.GetAncestor.argtypes = [wt.HWND, wt.UINT]
u.FindWindowW.restype = wt.HWND; u.FindWindowExW.restype = wt.HWND
u.FindWindowExW.argtypes = [wt.HWND, wt.HWND, wt.LPCWSTR, wt.LPCWSTR]
u.GetShellWindow.restype = wt.HWND
u.SendMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]; u.SendMessageW.restype = ctypes.c_ssize_t
u.GetWindowLongW.argtypes = [wt.HWND, ctypes.c_int]

setup, shots = Path(sys.argv[1]).resolve(), Path(sys.argv[2])
shots.mkdir(parents=True, exist_ok=True)
APP = Path(os.environ["LOCALAPPDATA"]) / "Programs/App Wallet/AppWallet.exe"
DATA = Path(os.environ["APPDATA"]) / "App Wallet"
DESK = Path(os.environ["USERPROFILE"]) / "Desktop"
failed = 0
grabbed = ""
report = []


def note(name, info):
    report.append(f"{name}: {info}")
    print(report[-1].encode('ascii', 'replace').decode(), flush=True)
    (shots / "results.txt").write_text("\n".join(report), encoding="utf-8")


def check(name, ok, info=""):
    global failed
    failed += not ok
    note(("OK      " if ok else "FAILED  ") + name, info or "-")
    if not ok: print(f"::error title=FAILED - {name}::{info or '-'}", flush=True)


def shot(name):
    ImageGrab.grab(all_screens=True).save(shots / f"{name}.png")


def cls(h):
    b = ctypes.create_unicode_buffer(100); u.GetClassNameW(wt.HWND(h), b, 100); return b.value


def title(h):
    b = ctypes.create_unicode_buffer(200); u.GetWindowTextW(wt.HWND(h), b, 200); return b.value


def windows(want):
    r = []
    @ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    def cb(h, _):
        if cls(h) == want and u.IsWindowVisible(wt.HWND(h)):
            q = wt.RECT(); u.GetWindowRect(wt.HWND(h), ctypes.byref(q)); r.append((h, title(h), q.left, q.top, q.right, q.bottom))
        return True
    u.EnumWindows(cb, 0)
    return r


def body(t):  # the wallet itself inside its window (see PADX, PADT in tiles.cpp)
    s = u.GetDpiForSystem() / 96
    return t[2] + 22 * s, t[3] + 14 * s, t[4] - 22 * s, t[5] - 42 * s


def overlaps():
    b = [body(t) for t in windows("AppWalletTile")]
    p = [(x0 - 6, y0 - 4, x1 + 6, y1 + 38) for x0, y0, x1, y1 in b]
    return sum(a[0] < c[2] - 1.6 and c[0] < a[2] - 1.6 and a[1] < c[3] - 1.6 and c[1] < a[3] - 1.6 for i, a in enumerate(p) for c in p[i + 1:])


def top_at(x, y):
    h = u.WindowFromPoint(wt.POINT(int(x), int(y)))
    return u.GetAncestor(h, 2)


def mouse(x, y, flags=()):
    u.SetCursorPos(int(x), int(y)); time.sleep(.05)
    for f in flags: u.mouse_event(f, 0, 0, 0, 0); time.sleep(.05)


def click(x, y): mouse(x, y, (2, 4))
def rclick(x, y): mouse(x, y, (8, 16))


def key(*vks):
    for v in vks: u.keybd_event(v, 0, 0, 0)
    for v in reversed(vks): u.keybd_event(v, 0, 2, 0)
    time.sleep(.1)


def drag(x0, y0, x1, y1, hold=None):
    global grabbed
    mouse(x0, y0); time.sleep(.2)
    grabbed = f"took hold of {cls(top_at(x0, y0))} [{title(top_at(x0, y0))}]"
    mouse(x0, y0, (2,))
    for i in range(1, 11): mouse(x0 + (x1 - x0) * i / 10, y0 + (y1 - y0) * i / 10); u.mouse_event(1, 0, 0, 0, 0)
    time.sleep(.3)
    if hold: shot(hold)
    u.mouse_event(4, 0, 0, 0, 0); time.sleep(.5)


def clear_desktop():  # the test machine has windows of its own open: a console, sometimes System Properties
    for c in ("CASCADIA_HOSTING_WINDOW_CLASS", "ConsoleWindowClass"):
        for q in windows(c): u.ShowWindow(wt.HWND(q[0]), 6)
    for q in windows("#32770"): u.PostMessageW(wt.HWND(q[0]), 0x10, 0, 0)
    time.sleep(1.5)


def running(exe): return exe.lower() in subprocess.run(["tasklist"], capture_output=True, text=True).stdout.lower()
def start(): subprocess.Popen([str(APP), "--autostart"]); time.sleep(5)
def stop(): subprocess.run([str(APP), "--quit"]); time.sleep(1)
def centre(t): b = body(t); return (b[0] + b[2]) / 2, (b[1] + b[3]) / 2
def tile(name): return next(t for t in windows("AppWalletTile") if t[1] == name)
def saved(): return json.loads((DATA / "wallets.json").read_text(encoding="utf-8"))


# --- the desktop itself
shell = u.GetShellWindow()
view = u.FindWindowExW(shell, None, "SHELLDLL_DefView", None) if shell else None
w = None
while not view:
    w = u.FindWindowExW(None, w, "WorkerW", None)
    if not w: break
    view = u.FindWindowExW(w, None, "SHELLDLL_DefView", None)
icons = u.FindWindowExW(view, None, "SysListView32", None) if view else None
sp = u.SendMessageW(icons, 0x1033, 0, 0) if icons else 0
note("Desktop", f"Windows {sys.getwindowsversion().build}, screen {u.GetSystemMetrics(0)}x{u.GetSystemMetrics(1)}, scale {u.GetDpiForSystem() / 96}, icons on the desktop: {bool(icons)}, icon spacing {sp & 0xFFFF}x{sp >> 16 & 0xFFFF}")

ps = "$s=(New-Object -ComObject WScript.Shell).CreateShortcut($args[0]);$s.TargetPath=$args[1];$s.Save()"
DESK.mkdir(exist_ok=True)
for n, t in (("Notes", "notepad.exe"), ("Command", "cmd.exe"), ("Registry", "regedt32.exe"), ("Tasks", "Taskmgr.exe")):
    subprocess.run(["powershell", "-NoProfile", "-Command", f"& {{{ps}}} '{DESK / (n + '.lnk')}' 'C:\\Windows\\System32\\{t}'"])

# --- wallets as version 1.0 saved them, on top of each other
def item(i, name, target, shell=False): return {"id": i, "name": name, "target": target, "copy": "", "shell": shell, "fromDesktop": False}
sysd = "C:\\Windows\\System32\\"
apps = [item("a1", "Notepad", sysd + "notepad.exe"), item("a2", "Settings", "shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel", True),
        item("a3", "Command Prompt", sysd + "cmd.exe"), item("a4", "Edge", "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe"), item("a5", "Task Manager", sysd + "Taskmgr.exe"),
        item("a6", "Registry", "C:\\Windows\\regedit.exe")]
mon = "\\\\.\\DISPLAY1"
v1 = {"version": 1, "settings": {"theme": 2, "desktopIcons": 2, "locked": False}, "wallets": [
    {"id": "one", "name": "Engineering Programs", "color": "2F5BB7", "size": 1, "onTop": False, "monitor": mon, "fromRight": True, "fromBottom": False, "dx": 4, "dy": 4, "items": apps},
    {"id": "two", "name": "werwre", "color": "B33745", "size": 1, "onTop": False, "monitor": mon, "fromRight": True, "fromBottom": False, "dx": 75, "dy": 4, "items": [dict(a, id="b" + a["id"]) for a in apps[:3]]}]}
DATA.mkdir(exist_ok=True)
(DATA / "wallets.json").write_text(json.dumps(v1), encoding="utf-8")

subprocess.run([str(setup), "/S"], check=True); time.sleep(2)
check("Installs without administrator rights", APP.exists(), str(APP))
clear_desktop(); start(); shot("1-updated-from-1.0")
t = windows("AppWalletTile")
check("Wallets from version 1.0 are still there", len(t) == 2, str([x[1] for x in t]))
check("Overlapping wallets were separated", overlaps() == 0, str([tuple(map(round, body(x))) for x in t]))

# --- dragging one onto the other
clear_desktop()
a, b = centre(tile("werwre")), centre(tile("Engineering Programs"))
drag(*a, a[0] - 300, a[1] + 250); moved = centre(tile("werwre"))
check("A wallet can be dragged", abs(moved[0] - a[0] + 300) < 14 and abs(moved[1] - a[1] - 250) < 14, f"{a} -> {moved}, {grabbed}")
drag(*moved, *b); shot("2-dropped-on-another")
check("Dropping a wallet on another keeps them apart", overlaps() == 0, str([tuple(map(round, body(x))) for x in windows("AppWalletTile")]))

# --- lining up with a real desktop icon
rep = Path(os.environ["TEMP"]) / "app-wallet-report.txt"
subprocess.run([str(APP), "--report", str(rep)]); lines = rep.read_text(encoding="utf-8").splitlines()
real = [tuple(map(int, x.split()[1:])) for x in lines if x.startswith("icon ")]
note("Report", " | ".join(x for x in lines if not x.startswith("icon ")) + f" | icons {real[:12]}")
check("Desktop icon positions are read", len(real) >= 4, str(len(real)))
if real:
    clear_desktop()
    ix, iy, iw = max(real)  # an icon in the last column
    x0, y0, x1, y1 = body(tile("werwre")); cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    drag(cx, cy, cx + (ix + 4 - x0), 520, hold="2a-guide")
    n = body(tile("werwre")); check("Moving lines up with a desktop icon", abs(n[0] - ix) < 1.5, f"icon at {ix}, wallet at {n[0]}, {grabbed}")
    clear_desktop()
    x0, y0, x1, y1 = n; cy = (y0 + y1) / 2
    others = [r for r in real if abs(r[0] + r[2] - x1) > 20]
    drag(x1 - 2, cy, ix + (sp & 0xFFFF) + iw - 5, cy); n = body(tile("werwre"))
    note("Resizing next to icons", f"{(x0, y0, x1, y1)} -> {n}")

# --- resizing by the lower left corner
clear_desktop()
c = centre(tile("werwre")); drag(*c, 500, 330)
x0, y0, x1, y1 = body(tile("werwre")); drag(x0 + 2, y1 - 2, x0 - 90, y1 + 60)
n = body(tile("werwre")); check("Dragging a corner resizes a wallet", n[0] < x0 - 70 and n[3] > y1 + 40 and abs(n[2] - x1) < 2, f"{(x0, y0, x1, y1)} -> {n}, {grabbed}")

shot("2b-resized")

# --- a real desktop icon dropped on a wallet
clear_desktop()
before = len(saved()["wallets"][1]["items"])
drag(39, (sp >> 16 & 0xFFFF) + 26, *centre(tile("werwre"))); time.sleep(2); shot("2c-icon-dropped")
after = saved()["wallets"][1]["items"]
check("A desktop icon can be dropped on a wallet", len(after) == before + 1, f"{[x['name'] for x in after]}, {grabbed}")

# --- behind windows, but visible with Win+D
subprocess.Popen(["mspaint.exe"] if Path(sysd + "mspaint.exe").exists() else ["notepad.exe"]); time.sleep(4)
fg = u.GetForegroundWindow(); u.ShowWindow(wt.HWND(fg), 3); time.sleep(1.5)
p = centre(tile("Engineering Programs")); shot("3-window-in-front")
check("Wallets stay behind normal windows", cls(top_at(*p)) != "AppWalletTile", f"in front: {cls(top_at(*p))} [{title(top_at(*p))}]")
key(0x5B, 0x44); time.sleep(2.5); shot("4-win-d")
check("Win+D: wallets stay visible", cls(top_at(*p)) == "AppWalletTile", f"in front: {cls(top_at(*p))}, foreground: {cls(u.GetForegroundWindow())}")

# --- opening
click(*p); time.sleep(1.2); shot("5-open")
pan = windows("AppWalletPanel")
check("A click opens the wallet", len(pan) == 1, str([x[1] for x in pan]))
check("The open wallet is in front", bool(pan) and cls(top_at(*p)) == "AppWalletPanel", cls(top_at(*p)))
key(0x1B); time.sleep(.8); check("Esc closes it", not windows("AppWalletPanel"))
key(0x5B, 0x44); time.sleep(2); shot("6-win-d-again")
check("After Win+D the wallets go behind windows again", cls(top_at(*p)) != "AppWalletTile", f"in front: {cls(top_at(*p))}")
subprocess.run(["taskkill", "/F", "/IM", "mspaint.exe"], capture_output=True); subprocess.run(["taskkill", "/F", "/IM", "notepad.exe"], capture_output=True); time.sleep(1)
click(*p); time.sleep(1); key(0x4E); key(0x0D); time.sleep(3)   # N, Enter
check("Starting a program from a wallet", running("notepad.exe")); shot("7-started-notepad")
subprocess.run(["taskkill", "/F", "/IM", "notepad.exe"], capture_output=True); time.sleep(1)
click(*p); time.sleep(1); key(0x53); key(0x0D); time.sleep(5)   # S = Settings, a Store-style app
check("Starting a Store-style app (Settings)", running("SystemSettings.exe")); subprocess.run(["taskkill", "/F", "/IM", "SystemSettings.exe"], capture_output=True); time.sleep(1)

# --- the ribbon: remove an icon, undo, rename in place
s1 = u.GetDpiForSystem() / 96
def panel(): return windows("AppWalletPanel")[0]
click(*p); time.sleep(1.2)
q = panel(); left, top = q[2] + 44 * s1, q[3] + 44 * s1     # corner of the open wallet inside its window
def names(): return [x["name"] for x in next(w for w in saved()["wallets"] if w["id"] == "one")["items"]]
had = names()
click(left + 8 * s1 + 3.5 * ((q[4] - q[2]) / s1 - 88 - 16) / 6 * s1, top + 64 * s1); time.sleep(.6); shot("7a-remove")
q = panel(); left, top = q[2] + 44 * s1, q[3] + 44 * s1
click(left + 65 * s1, top + 140 * s1); time.sleep(.6); less = names()
key(0x11, 0x5A); time.sleep(.6)
check("Remove and undo in the ribbon", len(less) == len(had) - 1 and names() == had, f"{len(had)} -> {len(less)} -> {len(names())}")
key(0x1B); time.sleep(.3); key(0x71); time.sleep(.6)    # F2: rename in place
for v in "TOOLS": key(ord(v))
shot("7b-rename"); key(0x0D); time.sleep(.8)
check("Renaming in the title", any(w["name"].lower() == "tools" for w in saved()["wallets"]), str([w["name"] for w in saved()["wallets"]]))
key(0x71); time.sleep(.5)
for ch in "Engineering Programs":
    r = u.VkKeyScanW(ctypes.c_wchar(ch)); key(*([0x10] if r & 0x100 else []), r & 0xFF)
key(0x0D); time.sleep(.6); key(0x1B); time.sleep(.8)

# --- quick search from anywhere
key(0x11, 0x12, 0x20); time.sleep(2); shot("7c-search")
check("Ctrl+Alt+Space opens quick search", any("Quick search" in x[1] for x in windows("AppWalletDialog")))
for v in "REGIS": key(ord(v))
key(0x0D); time.sleep(3); check("Quick search starts a program", running("regedit.exe")); subprocess.run(["taskkill", "/F", "/IM", "regedit.exe"], capture_output=True); time.sleep(1)

# --- the program window, as from the Start menu
subprocess.run(["cmd", "/c", "start", "", str(Path(os.environ["APPDATA"]) / "Microsoft/Windows/Start Menu/Programs/App Wallet.lnk")]); time.sleep(3)
m = [x for x in windows("AppWalletDialog") if x[1] == "App Wallet"]; shot("7d-window")
check("The Start menu opens the program window", len(m) == 1 and u.GetForegroundWindow() == m[0][0], str(m))
if m:
    rclick(m[0][2] + 8 + 282 * s1, m[0][3] + 31 * s1 + 155 * s1); time.sleep(.8); key(0x43); time.sleep(3); shot("7e-icon")
    icons = [x for x in windows("#32770") if "con" in x[1]]
    if icons:   # an icon in the list, then OK
        click(icons[0][2] + 30, icons[0][3] + 212); time.sleep(.5); click(icons[0][4] - 130, icons[0][5] - 23); time.sleep(1.5)
    own = [i.get("icon") for w in saved()["wallets"] for i in w["items"] if i.get("icon")]
    check("Change icon opens Windows' icon list and keeps the choice", bool(icons and own), f"{[x[1] for x in windows('#32770')]} {own}"); shot("7e-icon2")
    click(m[0][2] + 8 + 70 * s1, m[0][5] - 8 - 27 * s1); time.sleep(.8); shot("7e-settings")
    u.PostMessageW(wt.HWND(m[0][0]), 0x10, 0, 0); time.sleep(.8)

# --- folders
rclick(*p); time.sleep(.8); key(0x41); time.sleep(.2); key(0x41); time.sleep(.2); key(0x0D); time.sleep(3); shot("7f-folders")
for v in "WIND": key(ord(v))
key(0x1B); time.sleep(.6)

# --- list of programs
rclick(*p); time.sleep(.8); key(0x41); time.sleep(.3)   # "Add programs..." and "Add a file..." both begin with A: choose the first
key(0x0D); time.sleep(7); shot("8-programs")
check("The list of programs opens", bool(windows("AppWalletDialog")), str([x[1] for x in windows("AppWalletDialog")]))
key(0x1B); time.sleep(.8)

# --- look window
rclick(*p); time.sleep(.8); key(0x4E); time.sleep(.3)
if windows("#32768"): key(0x0D)
time.sleep(1.5); shot("9-look")
d = windows("AppWalletDialog"); check("The look page opens", any(x[1] == "App Wallet" for x in d), str([x[1] for x in d]))
key(0x1B); time.sleep(.8); stop()

# --- sizes in icons, transparency, outline
j = saved()
check("New settings are saved", j["version"] == 2 and "clear" in j["wallets"][0], str({k: v for k, v in j["wallets"][1].items() if k != "items"}))
base = j["wallets"][0]
j["wallets"] = []
for i, (n, cx, cy, clear, line, col) in enumerate([("One icon", 1, 1, 0, 4, "2F5BB7"), ("Two icons", 2, 1, .4, 3, "B33745"), ("Four icons", 2, 2, .7, 2, "0F7674"), ("Clear", 1, 1, 1, 0, "7D6510"), ("Thick", 1, 1, 0, 10, "8E3B83")]):
    q = json.loads(json.dumps(base)); q.update(id=f"n{i}", name=n, cellsX=cx, cellsY=cy, clear=clear, outline=line, color=col, fromRight=False, fromBottom=False, dx=170 + i * 5, dy=6)
    for k in q["items"]: k["id"] += str(i)
    j["wallets"].append(q)
(DATA / "wallets.json").write_text(json.dumps(j), encoding="utf-8")
start(); shot("10-sizes")
one, two = body(tile("One icon")), body(tile("Two icons"))
cw = (sp & 0xFFFF) or 76
check("Two icons is exactly one icon place wider", abs((two[2] - two[0]) - (2 * cw - 12)) < 2.1, f"one {one[2] - one[0]}, two {two[2] - two[0]}, icon place {cw}")
check("Nothing overlaps", overlaps() == 0)
b = body(tile("Four icons")); click((b[0] + b[2]) / 2, b[3] + 14); time.sleep(1.2); shot("11-four-open")
check("A click on the name opens the wallet", bool(windows("AppWalletPanel"))); key(0x1B); time.sleep(.6)
stop()

# --- a ribbon on the desktop: icons pop out, one click starts them; folders too
base["items"] = [item("r1", "Notepad", sysd + "notepad.exe"), {**item("r2", "Windows folder", "C:\\Windows"), "folder": True}, item("r3", "Command Prompt", sysd + "cmd.exe"), item("r4", "Registry", "C:\\Windows\\regedit.exe")]
base.update(name="Ribbon", id="rib", cellsX=0, cellsY=0, w=72, h=280, clear=.4, outline=4, color="2F5BB7", fromRight=True, fromBottom=False, dx=40, dy=30)
j = saved(); j["wallets"] = [base]; (DATA / "wallets.json").write_text(json.dumps(j), encoding="utf-8")
clear_desktop(); start()
x0, y0, x1, y1 = body(tile("Ribbon")); mid = (x0 + x1) / 2; ys = [(y0 + y1) / 2 + (i - 1.5) * 59.3 for i in range(4)]  # where the four icons are
mouse(mid, ys[1]); u.mouse_event(1, 1, 0, 0, 0); time.sleep(1.2); shot("12-pop-out")
click(mid, ys[0]); time.sleep(3); check("One click on a desktop ribbon icon starts it", running("notepad.exe") and not windows("AppWalletPanel"), str([x[1] for x in windows("AppWalletPanel")]))
subprocess.run(["taskkill", "/F", "/IM", "notepad.exe"], capture_output=True); time.sleep(1)
before = {x[0] for x in windows("CabinetWClass")}
click(mid, ys[1]); time.sleep(6); new = [x for x in windows("CabinetWClass") if x[0] not in before]
check("One click on a folder opens it", len(new) == 1, str([x[1] for x in new])); shot("13-folder")
for x in new: u.PostMessageW(wt.HWND(x[0]), 0x10, 0, 0)
time.sleep(1)
for i in range(12): x0, y0, x1, y1 = body(tile("Ribbon")); drag(x0 + 1, (y0 + y1) / 2, x0 + (-90 if i % 2 == 0 else 90), (y0 + y1) / 2)
mem = subprocess.run(["tasklist", "/FI", "IMAGENAME eq AppWallet.exe", "/FO", "CSV", "/NH"], capture_output=True, text=True).stdout.strip().split('","')[-1]
note("Memory after resizing", mem.strip('"'))
stop()

un = APP.parent / "Uninstall.exe"
subprocess.run([str(un), "/S"]); time.sleep(5)
check("Uninstall removes the app and keeps the wallets", not APP.exists() and (DATA / "wallets.json").exists())
print(f"::notice title={sum(r.startswith('OK') for r in report)} checks passed, {failed} failed::" + "%0A".join(report).encode("ascii", "replace").decode(), flush=True)
sys.exit(1 if failed else 0)
