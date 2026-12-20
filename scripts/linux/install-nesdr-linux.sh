#!/usr/bin/env bash
# Install USB permissions for the Nooelec NESDR SMArt v5 (RTL2832U + R820T2/R860).
# Driver switching is done in-process with libusb. The dvb_usb_rtl28xxu module
# can stay loaded; do not blacklist it.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"

if [[ "${EUID}" -ne 0 ]]; then
  echo "Re-running with sudo..."
  exec sudo "$0" "$@"
fi

install -m 0644 "${ROOT}/99-nesdr-smart-v5.rules" /etc/udev/rules.d/99-nesdr-smart-v5.rules

if command -v udevadm >/dev/null 2>&1; then
  udevadm control --reload-rules
  udevadm trigger
fi

echo "NESDR SMArt v5 udev rules installed."
echo "Unplug and replug the dongle, then start nesdr-receiver."
echo "SDR/DAB and DVB-T switching no longer needs a helper, blacklist, or password prompt."
