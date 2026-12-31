# App Wallet

Named wallets on the Windows desktop that hold your program icons. Click a wallet and it grows to show every program inside. Click a program to start it.

![Wallets in different sizes and looks, next to the look window](docs/preview.png)

*The icons in this picture are stand-ins.*

## Install
Download [App-Wallet-Setup.zip](https://github.com/rady-radwan/app_wallet/raw/main/download/App-Wallet-Setup.zip) (version 1.1.0), unzip it and run `App-Wallet-Setup.exe`. Windows 10 or 11, 64-bit. No administrator rights needed.

The app isn't signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**.

## Use
- **Add programs:** drag icons from the desktop onto a wallet, or open it and press **+**.
- **Move:** drag a wallet. Wallets never overlap; one dropped on another moves to the closest free place.
- **Resize:** drag any edge or corner, or choose 1 icon, 2 icons or 4 icons to match the desktop's icons.
- **Change the look:** right-click a wallet, then **Name, look and size**. Color, transparency, outline thickness, round corners, light or dark, for one wallet or for all.
- **New wallet, settings, quit:** right-click any wallet, or the App Wallet icon next to the clock.

## Build
Every push builds the installer and tests it on a real Windows desktop (see **Actions**). Publishing a release on GitHub with a tag such as `v1.1.0` attaches the installer to it.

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
| `src/tiles.cpp` | the closed wallets: sizes, moving, resizing, keeping them apart, drag and drop |
| `src/panel.cpp` | the open wallet: animation, icons, rearranging |
| `src/dialogs.cpp` | new wallet, look window, program list, questions |
| `src/shellx.cpp` | shortcuts, icons, starting programs, list of installed programs |
| `src/gfx.cpp` | drawing |
| `src/store.cpp` | saving |
| `installer/setup.nsi` | installer |
| `tests/windows_check.py` | the test that runs on Windows |

Wallets are saved in `%APPDATA%\App Wallet\wallets.json`. Shortcuts are copied to the `shortcuts` folder next to it, so a wallet keeps working after the desktop icon is deleted.
