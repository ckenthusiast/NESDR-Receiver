# NESDR Receiver — Linux packaging (v25)

Builds the Linux RPM and DEB packages of NESDR Receiver 1.0.25:

- `nesdr-receiver-1.0.25-1.x86_64.rpm` (Fedora and other RPM distributions)
- `nesdr-receiver_1.0.25_amd64.deb` (Debian, Ubuntu and derivatives)

## What the packages install

| Path | Content |
| --- | --- |
| `/usr/bin/nesdr-receiver` | Launcher script; puts the bundled FFmpeg first on `PATH`, then starts the app |
| `/usr/lib/nesdr-receiver/nesdr-receiver` | The application |
| `/usr/lib/nesdr-receiver/{fonts,freqdb,civilian_radio}` | Fonts, frequency database, Civilian Radio database |
| `/usr/lib/nesdr-receiver/ffmpeg/{ffmpeg,ffplay}` | Bundled LGPL FFmpeg 8.1 build (BtbN linux64 LGPL) for DVB-T / Freeview TV and radio playback and the TV "Pop Out" window |
| `/usr/lib/nesdr-receiver/ffmpeg/FFMPEG-LICENSE.txt`, `FFMPEG-SOURCE.txt` | FFmpeg licence and source information |
| `/usr/lib/udev/rules.d/99-nesdr-smart-v5.rules` | USB access rule for the NESDR SMArt v5 (0bda:2838 / 0bda:2832); rules are reloaded after install |
| `/usr/share/applications/nesdr-receiver.desktop` | Application menu entry |

FFmpeg is bundled so TV playback works without installing FFmpeg separately.
The bundled binaries are only used by NESDR Receiver; they are not installed system-wide.

The RTL-SDR library is loaded at runtime (`dlopen` of `librtlsdr.so.0`,
`librtlsdr.so.2` or `librtlsdr.so`), so one build works with both Debian's and
Fedora's librtlsdr. Runtime dependencies: GLFW 3, OpenGL, libcurl and librtlsdr
(RPM: `rtl-sdr`; DEB: `librtlsdr0` or `librtlsdr2`).

## Files

- `build-packages.sh [OUTPUT_DIR]` — builds both packages (default output: `../packages` next to the repository).
- `nesdr-receiver.spec` — RPM spec used by the script.
- `nesdr-receiver.sh` — the `/usr/bin/nesdr-receiver` launcher.
- `nesdr-receiver.desktop` — desktop entry.
- `FFMPEG-LICENSE.txt`, `FFMPEG-SOURCE.txt` — bundled FFmpeg licence and source notes.

## Build requirements

cmake, a C++20 compiler, git, rpmbuild, dpkg-deb, tar, xz, curl and sha256sum,
plus the development packages for GLFW, OpenGL and libcurl. The CMake build
downloads Dear ImGui, GLFW (if missing), miniaudio and nlohmann/json. The FFmpeg
archive is downloaded once and cached in `packaging/linux/ffmpeg/` (not stored in git),
and its SHA-256 is checked against the published checksum.

```
packaging/linux/build-packages.sh
sudo dnf install ./nesdr-receiver-1.0.25-1.x86_64.rpm
sudo apt install ./nesdr-receiver_1.0.25_amd64.deb
```

After installing, unplug and replug the dongle so the udev rule applies.
