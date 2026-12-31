# App Wallet

Named wallets on the Windows desktop that hold your programs and folders. Click a wallet and it grows to show everything inside, or make it larger and start programs right from the desktop.

![A wallet open, a ribbon of icons on the desktop, and the program window](docs/preview.png)

## Install
Download [App-Wallet-Setup.zip](https://github.com/rady-radwan/app_wallet/raw/main/download/App-Wallet-Setup.zip) (version 1.2.0), unzip it and run `App-Wallet-Setup.exe`. Windows 10 or 11, 64-bit. No administrator rights needed.

The app isn't signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**.

## Use
**On the desktop**
- **Open a wallet:** click it. On a larger wallet, click its name or an empty spot.
- **Start a program from the desktop:** when a wallet is large enough, its icons pop out under the mouse and one click starts them.
- **Move and resize:** drag the wallet, or any edge or corner. It lines up with your desktop icons and the other wallets, and pink lines show with what. Hold Ctrl to move freely. Wallets never overlap.

**In the open wallet**
- **Ribbon:** add programs or folders, rename, remove (with Undo), sort, change the look.
- **Pin** keeps it open. Drag the title to move it, drag an edge to make it larger. Ctrl and the mouse wheel change the icon size.
- **Type** a few letters to find a program, then press Enter.

**The program window** (Start menu, or the icon next to the clock)
- **Programs:** everything in each wallet. Select several, rearrange, or drag them onto another wallet.
- **Look:** color, size, transparency, outline, round corners, for one wallet or for all.
- **Settings:** start with Windows, light or dark, line up wallets, back up and restore.

**Quick search:** Ctrl+Alt+Space finds and starts any program from anywhere.

## Build
Every push builds the installer and tests it on a real Windows desktop (see **Actions**). Publishing a release on GitHub with a tag such as `v1.2.0` attaches the installer to it.

To build it yourself on Ubuntu:

```
sudo apt install g++-mingw-w64-x86-64 nsis librsvg2-bin python3-pil
./build.sh
```

The result is `build/AppWallet.exe` and `build/App-Wallet-Setup.exe`.

## Code
Plain C++ (Win32, Direct2D, DirectWrite), one small .exe with nothing else to install.

| File | What it does |
|---|---|
| `src/main.cpp` | start-up, tray icon, menus, "Show desktop" (Win+D) |
| `src/tiles.cpp` | the closed wallets: sizes, moving, resizing, lining up, one-click icons, drag and drop |
| `src/panel.cpp` | the open wallet: ribbon, icons, rearranging, renaming, resizing |
| `src/dialogs.cpp` | program window, new wallet, list of programs and folders, quick search, questions |
| `src/shellx.cpp` | shortcuts, icons, starting programs, list of installed programs |
| `src/gfx.cpp` | drawing |
| `src/store.cpp` | saving |
| `installer/setup.nsi` | installer |
| `tests/windows_check.py` | the test that runs on Windows |

Wallets are saved in `%APPDATA%\App Wallet\wallets.json`. Shortcuts are copied to the `shortcuts` folder next to it, so a wallet keeps working after the desktop icon is deleted.
