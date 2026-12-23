# NESDR Receiver — Windows packaging (v24)

This folder holds the Windows packaging used for the v24 installer
`NESDR-Receiver-v24-Setup.exe`.

## Contents

- `installer.nsi` — NSIS installer script (per-user install to `%LOCALAPPDATA%\NESDR-Receiver`).
  Installs the app, `rtlsdr.dll`, the bundled LGPL FFmpeg decoder (`ffmpeg.exe`) with its
  licence and source notes, fonts, frequency databases, Civilian Radio database, and
  optionally Zadig 2.9 (WinUSB is the only Windows driver needed, for both radio and DVB-T).
  The staging folder, Zadig path and output file can be overridden with
  `-DSTAGE=`, `-DZADIG=` and `-DOUTFILE=`.
- `mingw-w64-x86_64.cmake` — CMake toolchain file for cross-building the Windows x64
  binaries from Linux with MinGW-w64.
- `install-nesdr-receiver.ps1` — alternative PowerShell installer used by the portable zip.
- `ZADIG.md`, `DRIVERS.md` — WinUSB driver notes shipped with the installer.
- `FFMPEG-LICENSE.txt`, `FFMPEG-SOURCE.txt` — licence and source information for the bundled FFmpeg.
- `../scripts/windows/ZADIG.md` — earlier driver notes kept in the source tree.

## Building the installer

1. Cross-build the app:
   `cmake -S . -B build-win -DCMAKE_TOOLCHAIN_FILE=packaging/windows/mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release`
   then `cmake --build build-win --parallel`.
2. Create a staging folder (default `packaging/windows/stage`) containing
   `nesdr-receiver.exe`, `rtlsdr.dll`, `ffmpeg.exe` (BtbN LGPL win64 build),
   `FFMPEG-LICENSE.txt`, `FFMPEG-SOURCE.txt`, `ZADIG.md`, `DRIVERS.md`,
   and the `fonts/`, `freqdb/` and `civilian_radio/` folders from `assets/`.
3. Put `zadig-2.9.exe` in `packaging/windows/zadig/` (or pass `-DZADIG=...`).
4. From this folder run `makensis installer.nsi` (NSIS 3).

The large binaries (`nesdr-receiver.exe`, `ffmpeg.exe`, `rtlsdr.dll`, `zadig-2.9.exe`,
and the installers themselves) are published as release assets, not stored in git.
