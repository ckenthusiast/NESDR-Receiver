#!/usr/bin/env bash
# Install udev permissions and blacklist the DVB kernel driver for the
# Nooelec NESDR SMArt v5 (RTL2832U + R820T2/R860).
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"

if [[ "${EUID}" -ne 0 ]]; then
  echo "Re-running with sudo..."
  exec sudo "$0" "$@"
fi

install -m 0644 "${ROOT}/99-nesdr-smart-v5.rules" /etc/udev/rules.d/99-nesdr-smart-v5.rules
install -m 0644 "${ROOT}/blacklist-dvb-usb-rtl28xxu.conf" /etc/modprobe.d/blacklist-dvb-usb-rtl28xxu.conf
install -d -m 0755 /usr/local/sbin
install -m 0755 "${ROOT}/nesdr-driver-switch" /usr/local/sbin/nesdr-driver-switch

# Passwordless driver switching for the local SDR groups. pkexec remains the
# fallback when this rule has not been installed yet.
cat > /etc/sudoers.d/nesdr-driver-switch <<'EOF'
%rtlsdr ALL=(root) NOPASSWD: /usr/local/sbin/nesdr-driver-switch dvbt, /usr/local/sbin/nesdr-driver-switch sdr
%video ALL=(root) NOPASSWD: /usr/local/sbin/nesdr-driver-switch dvbt, /usr/local/sbin/nesdr-driver-switch sdr
EOF
chmod 0440 /etc/sudoers.d/nesdr-driver-switch
if command -v visudo >/dev/null 2>&1; then
  visudo -cf /etc/sudoers.d/nesdr-driver-switch
fi

if command -v udevadm >/dev/null 2>&1; then
  udevadm control --reload-rules
  udevadm trigger
fi

if lsmod | grep -q '^dvb_usb_rtl28xxu'; then
  echo "Unloading dvb_usb_rtl28xxu..."
  modprobe -r dvb_usb_rtl28xxu || true
fi

echo "NESDR SMArt v5 Linux helpers installed."
echo "Driver switching helper: /usr/local/sbin/nesdr-driver-switch dvbt|sdr"
echo "Unplug and replug the dongle, then start nesdr-receiver."
