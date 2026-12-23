# Installing the WinUSB Driver with Zadig 2.9

**WinUSB is the only Windows driver needed** for NESDR Receiver — it powers both **Radio / SDR** (FM, AM, SW, VHF, UHF, DAB+, Analogue TV, RF Scanner) and **DVB-T / Freeview SD TV** with instant in-app switching.

## Steps

1. Plug in your **Nooelec NESDR SMArt v5** dongle.
2. Run `drivers\zadig.exe` (or use the Start Menu shortcut **Install NESDR WinUSB Driver (Zadig)**).
3. In Zadig, choose **Options → List All Devices**.
4. Select **Bulk-In, Interface (Interface 0)** with USB ID **0BDA 2838**.
5. Ensure the right-hand driver box says **WinUSB**.
6. Click **Replace Driver** (or **Install Driver**) and wait for completion.
7. Close Zadig and start **NESDR Receiver**.
