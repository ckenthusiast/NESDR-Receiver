# NESDR Receiver — Windows Driver Guide (Unified WinUSB)

NESDR Receiver v19 uses a **single Windows driver — WinUSB (installed via Zadig)** — for **everything**:

- **Radio / SDR**: FM, AM/MW/LW, Shortwave, VHF, UHF, Airband, Marine, DAB/DAB+, Analogue TV, and RF Scanner
- **Digital TV (DVB-T / Freeview SD)**: Driven directly over WinUSB via our built-in open-source RTL2832U + R820T userspace driver (ported from the Linux kernel `rtl28xxu` / `rtl2832` / `r820t` drivers)

You **do not** need a separate Realtek BDA TV driver and you **never** need to swap drivers when switching between Radio and Freeview SD TV.

## First-Time Driver Setup (Once Only)

1. Plug in your **Nooelec NESDR SMArt v5** (`VID_0BDA&PID_2838`).
2. Open **Zadig** (launched automatically during setup, or via **Start Menu → NESDR Receiver → Install NESDR WinUSB Driver (Zadig)**).
3. Click **Options → List All Devices**.
4. Select **Bulk-In, Interface (Interface 0)** (USB ID `0BDA 2838`).
5. Make sure the target driver on the right is **WinUSB**.
6. Click **Replace Driver** (or **Install Driver**).

Once WinUSB is installed, NESDR Receiver switches seamlessly between SDR and DVB-T Freeview SD inside the app.

## Live DVB-T Video & Audio Decoding

Live Freeview SD channel scanning (PAT/PMT/SDT) works out of the box over WinUSB.
For live MPEG-2 video and audio playback in the TV workspace, place `ffmpeg.exe` either in the NESDR Receiver install folder or anywhere on your Windows `PATH`.
