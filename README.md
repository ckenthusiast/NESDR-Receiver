# NESDR Receiver

Cross-platform C++20 desktop SDR receiver for the **Nooelec NESDR SMArt v5**
(RTL2832U + R820T2/R860, 0.5 PPM TCXO). The application is a native GUI
(Dear ImGui + GLFW + OpenGL 3) with live spectrum/waterfall, demodulation,
scanning, recording, and station memory.

Live reception uses a connected **NESDR SMArt v5**. **IQ file replay** can play
back recordings you captured earlier. With no dongle attached, the receiver
stays disconnected and silent.

## Features

- NESDR / RTL-SDR hardware controls: device list (name + serial), 250 kSPS–3.2 MSPS
  sample rates, auto gain, RTL AGC, R820T2/R860 discrete gain steps, PPM
  correction (default 0 for the SMArt v5 TCXO), direct sampling
  (Disabled / I / Q for HF), and offset tuning
- Real-time FFT spectrum (1024–16384), averaging, peak hold, dB range, passband
  overlay, and a scrolling waterfall with Classic / Viridis / Plasma / Grayscale
  palettes
- Click/drag tuning, mouse-wheel steps, zoom/pan, direct frequency entry, VFO A/B
- Demodulators: WFM (50 µs / 75 µs), NFM, AM, USB, LSB, CW with bandwidth,
  squelch, S-meter, AGC, volume, mute, and audio device selection
- Cockpit VFO with digit tuning, WFM RDS station name and Radio Text, S-meter,
  and top-level Basic, Advanced, DAB / DAB+, and Civilian Radio tabs
- DAB / DAB+ reception via the welle.io backend, Band III scan, service list,
  DLS, TII, and MOT slideshow when the NESDR is connected in SDR mode
- Civilian broadcast database for UK, European, and US FM, AM/MW/LW, and DAB
  stations, with search, Near Me, online sync, and one-click Tune
- UK/EU and US/NA band plans, built-in standard channels, SNR seek/scan, and a
  persisted lockout list
- Snap-to-peak autotune, AFC, and a custom band scanner
- Auto-named WAV and IQ recordings, inline playback, and IQ replay
- Bookmark manager with JSON persistence, CSV/JSON import/export, and session
  restore from the nesdr-smart-v5 config file

## Dependencies

| Component | Role |
| --- | --- |
| CMake 3.16+ | Build |
| C++20 compiler | GCC, Clang, or MSVC |
| GLFW 3 | Window / input (system package or FetchContent) |
| OpenGL 3.3 | Rendering |
| Dear ImGui 1.91.9 | GUI (fetched by CMake) |
| miniaudio 0.11.22 | WASAPI / PulseAudio / PipeWire / ALSA (fetched) |
| nlohmann/json 3.11.3 | Bookmarks and IQ metadata (fetched) |
| librtlsdr | Optional live hardware backend |

If `librtlsdr` is installed, CMake detects and links it. If it is absent, the
project still builds; the RTL-SDR backend then tries to load the library at
runtime. Without the library, or with no dongle attached, live capture stays
disconnected and IQ file replay remains available.

## Build on Linux

### Ubuntu / Debian

```bash
sudo apt-get update
sudo apt-get install -y cmake g++ pkg-config \
  libglfw3-dev libgl1-mesa-dev libglu1-mesa-dev \
  libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev \
  librtlsdr-dev libusb-1.0-0-dev libasound2-dev libpulse-dev

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
./build/nesdr-receiver
```

### Fedora

```bash
sudo dnf install -y cmake gcc-c++ pkgconf-pkg-config \
  glfw-devel mesa-libGL-devel libX11-devel libXrandr-devel \
  libXinerama-devel libXcursor-devel libXi-devel \
  rtl-sdr-devel libusb1-devel alsa-lib-devel pulseaudio-libs-devel

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/nesdr-receiver
```

### Arch Linux

```bash
sudo pacman -S --needed cmake gcc pkgconf glfw-x11 mesa libx11 libxrandr \
  libxinerama libxcursor libxi rtl-sdr libusb alsa-lib libpulse

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j"$(nproc)"
./build/nesdr-receiver
```

### Linux USB permissions and DVB driver

The kernel `dvb_usb_rtl28xxu` driver may claim the RTL2832U as a TV tuner.
The receiver detaches and reattaches that driver in-process with libusb, so
SDR/DAB and DVB-T can share the dongle without `pkexec`, `sudo`, `modprobe`,
or a password prompt. The kernel module can stay loaded. Install the udev
rule, then replug the dongle:

```bash
./scripts/linux/install-nesdr-linux.sh
```

Manual install:

```bash
sudo cp scripts/linux/99-nesdr-smart-v5.rules /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger
```

DAB and TV scan hits are stored in the sidebar **DAB & TV Quick List**
(`quick_list.json` in the app config directory).

## Build on Windows

### Visual Studio / MSVC

Install Visual Studio 2022 with the Desktop development with C++ workload and
CMake. From a Developer PowerShell:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
.\build\Release\nesdr-receiver.exe
```

CMake fetches GLFW, Dear ImGui, miniaudio, and nlohmann/json. If you have a
pre-built librtlsdr, place `rtl-sdr.h` / `rtlsdr.lib` where
`cmake/FindRtlSdr.cmake` can find them, or copy `rtlsdr.dll` next to the
executable so the backend can load it at runtime.

Install the WinUSB driver with Zadig before opening the dongle. See
[scripts/windows/ZADIG.md](scripts/windows/ZADIG.md).

### MSYS2 / MinGW

```bash
pacman -S --needed mingw-w64-x86_64-cmake mingw-w64-x86_64-gcc \
  mingw-w64-x86_64-glfw mingw-w64-x86_64-rtl-sdr

cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/nesdr-receiver.exe
```

## Using the receiver

1. Start `nesdr-receiver`. If a NESDR SMArt v5 is connected, the receiver opens
   it. If no dongle is attached, the status reads **No NESDR dongle connected**
   and the audio output stays silent.
2. Click the spectrum or waterfall to tune. Use the wheel to step, Ctrl+wheel
   to zoom, and right-drag to pan.
3. Choose a demodulator and bandwidth on the **Demod** tab.
4. Open **Hardware** to select a NESDR, set sample rate, gain, PPM, and
   Q-branch direct sampling for HF.
5. Use **Scanner** band presets, **Record** for WAV/IQ capture and playback,
   and **Memory** for bookmarks.

HF reception on the SMArt v5 uses **Q-branch direct sampling** from about
100 kHz to 24 MHz. Native tuner operation covers roughly 25–1750 MHz.

## CMake options

| Option | Default | Meaning |
| --- | --- | --- |
| `NESDR_BUILD_GUI` | ON | Build the desktop application |
| `NESDR_BUILD_TESTS` | ON | Build the CTest suite |
| `NESDR_ENABLE_RTLSDR` | ON | Detect and enable librtlsdr |
| `NESDR_FETCH_DEPS` | ON | Fetch ImGui, miniaudio, JSON, and GLFW if needed |

## Tests

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

The suite covers FFT, filters/decimation, WFM/NFM/AM/SSB/CW demodulators,
squelch, autotune/AFC, the scanner, WAV and IQ record/playback, bookmarks, and
the disconnected-hardware paths. Unit tests feed synthetic IQ into the DSP
helpers; the application itself does not offer a simulated receiver.

## License

Application source is provided for building and operating the receiver.
Third-party libraries retain their own licenses (Dear ImGui, GLFW, miniaudio,
nlohmann/json, librtlsdr).
