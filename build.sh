#!/bin/bash
# Builds AppWallet.exe and the installer on Linux (needs g++-mingw-w64-x86-64, nsis, librsvg2-bin, python3-pil)
set -e
cd "$(dirname "$0")"
mkdir -p build
if [ res/app.svg -nt res/app.ico ]; then
  python3 - <<'PY'
import subprocess, io
from PIL import Image
im=[]
for n in (16,20,24,32,40,48,64,128,256):
    d=subprocess.run(['rsvg-convert','-w',str(n),'-h',str(n),'res/app.svg'],capture_output=True,check=True).stdout
    im.append(Image.open(io.BytesIO(d)).convert('RGBA'))
im[-1].save('res/app.ico',sizes=[i.size for i in im],append_images=im[:-1])
PY
fi
T=x86_64-w64-mingw32
$T-windres -I res -i res/app.rc -o build/app.res.o
OBJ=""
for f in src/*.cpp; do
  o=build/$(basename ${f%.cpp}).o
  if [ "$f" -nt "$o" ] || [ src/common.h -nt "$o" ]; then echo "  $f"; $T-g++ -std=c++20 -O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -municode -c "$f" -o "$o" & fi
  OBJ="$OBJ $o"
done
for j in $(jobs -p); do wait $j; done
$T-g++ -municode -mwindows -static -s -Wl,--dynamicbase,--nxcompat,--high-entropy-va -o build/AppWallet.exe $OBJ build/app.res.o \
  -lole32 -loleaut32 -luuid -ld2d1 -ldwrite -lshlwapi -lshell32 -lcomctl32 -lgdi32 -luser32 -ladvapi32 -ldwmapi -lpropsys -lversion -lcomdlg32 -lcrypt32
ls -l build/AppWallet.exe
makensis -V2 installer/setup.nsi && ls -l build/App-Wallet-Setup.exe
