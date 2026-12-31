; App Wallet installer - for the current user, no administrator rights needed
Unicode true
Target amd64-unicode
!include MUI2.nsh
!include WinVer.nsh
!define NAME "App Wallet"
!define VER "1.2.0"
!define UN "Software\Microsoft\Windows\CurrentVersion\Uninstall\AppWallet"
Name "${NAME}"
OutFile "..\build\App-Wallet-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\App Wallet"
InstallDirRegKey HKCU "${UN}" "InstallLocation"
RequestExecutionLevel user
SetCompressor /SOLID lzma
ManifestDPIAware true
BrandingText " "
VIProductVersion "1.2.0.0"
VIAddVersionKey "ProductName" "${NAME}"
VIAddVersionKey "FileDescription" "${NAME} Setup"
VIAddVersionKey "FileVersion" "${VER}"
VIAddVersionKey "ProductVersion" "${VER}"
VIAddVersionKey "CompanyName" "Rady Radwan"
VIAddVersionKey "LegalCopyright" "Rady Radwan"
!define MUI_ICON "..\res\app.ico"
!define MUI_UNICON "..\res\app.ico"
!define MUI_WELCOMEFINISHPAGE_BITMAP "side.bmp"
!define MUI_ABORTWARNING
!define MUI_WELCOMEPAGE_TITLE "Install App Wallet"
!define MUI_WELCOMEPAGE_TEXT "App Wallet keeps your program icons in named wallets on the desktop. Click a wallet and it opens to show everything inside.$\r$\n$\r$\nIt installs for you only and starts with Windows. You can turn that off in its Settings menu."
!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_TITLE "App Wallet is ready"
!define MUI_FINISHPAGE_TEXT "Your wallets sit on the desktop. To make another one, right-click any wallet, or the App Wallet icon next to the clock."
!define MUI_FINISHPAGE_RUN "$INSTDIR\AppWallet.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Open App Wallet now"
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "English"

Function .onInit
  ${IfNot} ${AtLeastWin10}
    MessageBox MB_ICONSTOP "App Wallet needs Windows 10 or 11."
    Abort
  ${EndIf}
FunctionEnd

Section
  SetOutPath "$INSTDIR"
  ; close a running copy before replacing it
  IfFileExists "$INSTDIR\AppWallet.exe" 0 +3
    ExecWait '"$INSTDIR\AppWallet.exe" --quit'
    Sleep 400
  File "..\build\AppWallet.exe"
  WriteUninstaller "$INSTDIR\Uninstall.exe"
  CreateShortcut "$SMPROGRAMS\App Wallet.lnk" "$INSTDIR\AppWallet.exe"
  ; start with Windows on a first install; an update keeps the person's choice
  ReadRegStr $0 HKCU "${UN}" "DisplayVersion"
  StrCmp $0 "" 0 +2
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "App Wallet" '"$INSTDIR\AppWallet.exe" --autostart'
  WriteRegStr HKCU "${UN}" "DisplayName" "${NAME}"
  WriteRegStr HKCU "${UN}" "DisplayVersion" "${VER}"
  WriteRegStr HKCU "${UN}" "Publisher" "Rady Radwan"
  WriteRegStr HKCU "${UN}" "DisplayIcon" "$INSTDIR\AppWallet.exe"
  WriteRegStr HKCU "${UN}" "InstallLocation" "$INSTDIR"
  WriteRegStr HKCU "${UN}" "UninstallString" '"$INSTDIR\Uninstall.exe"'
  WriteRegStr HKCU "${UN}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" /S'
  WriteRegDWORD HKCU "${UN}" "NoModify" 1
  WriteRegDWORD HKCU "${UN}" "NoRepair" 1
  WriteRegDWORD HKCU "${UN}" "EstimatedSize" 800
SectionEnd

Section "Uninstall"
  ExecWait '"$INSTDIR\AppWallet.exe" --quit'
  Sleep 400
  Delete "$INSTDIR\AppWallet.exe"
  Delete "$INSTDIR\Uninstall.exe"
  RMDir "$INSTDIR"
  Delete "$SMPROGRAMS\App Wallet.lnk"
  DeleteRegValue HKCU "Software\Microsoft\Windows\CurrentVersion\Run" "App Wallet"
  DeleteRegKey HKCU "${UN}"
  MessageBox MB_YESNO|MB_ICONQUESTION|MB_DEFBUTTON2 "Also delete your wallets?$\r$\n$\r$\nChoose No to find them again if you install App Wallet later. Your programs stay installed either way." /SD IDNO IDNO keep
    RMDir /r "$APPDATA\App Wallet\shortcuts"
    Delete "$APPDATA\App Wallet\wallets.json"
    Delete "$APPDATA\App Wallet\wallets.json.bak"
    RMDir "$APPDATA\App Wallet"
  keep:
SectionEnd
