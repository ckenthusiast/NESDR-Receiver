# Windows driver setup for the Nooelec NESDR SMArt v5

Windows does not ship a WinUSB driver for the RTL2832U. Install one with Zadig
before NESDR Receiver can open the dongle.

1. Plug in the NESDR SMArt v5.
2. Download Zadig from https://zadig.akeo.ie/ and run it.
3. Open **Options → List All Devices**.
4. Select the NESDR / RTL2832U interface. Common names:
   - `Bulk-In, Interface (Interface 0)`
   - `NESDR SMArt`
   - `RTL2838UHIDIR`
5. Confirm the USB ID is `0BDA 2838` or `0BDA 2832`. Do not replace the driver
   of an unrelated device.
6. Choose **WinUSB** as the target driver.
7. Click **Replace Driver** (or **Install Driver**) and wait for it to finish.
8. Unplug and replug the dongle.

If the device still does not appear, open Device Manager and check that the
interface is bound to WinUSB rather than a DVB-T driver.

NESDR Receiver also needs `rtlsdr.dll` (and usually `libusb-1.0.dll`) next to
`nesdr-receiver.exe` or on `PATH`. Pre-built RTL-SDR Windows packages are
available from the osmocom / rtl-sdr project. The application starts without
the DLL and falls back to the simulated source and IQ replay.
