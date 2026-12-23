#!/usr/bin/env bash
# Build the NESDR Receiver Linux RPM and DEB packages (v26).
#
# Usage: packaging/linux/build-packages.sh [OUTPUT_DIR]
#
# Produces:
#   nesdr-receiver-1.0.29-1.x86_64.rpm
#   nesdr-receiver_1.0.29_amd64.deb
#
# Both packages contain the application, its fonts and databases, the udev rule
# for the NESDR SMArt v5, and the LGPL FFmpeg/ffplay binaries used for TV
# playback (placed first on PATH by the /usr/bin/nesdr-receiver launcher).
#
# Requirements: cmake, a C++20 compiler, git, rpmbuild (for the RPM), dpkg-deb,
# tar, xz, curl, sha256sum, and network access for the CMake dependencies and
# the FFmpeg download (the FFmpeg archive is cached in packaging/linux/ffmpeg/).
set -euo pipefail

VERSION=1.0.31
RELEASE=1
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
OUT="$(mkdir -p "${1:-$ROOT/../packages}" && cd "${1:-$ROOT/../packages}" && pwd)"
WORK="${NESDR_PKG_WORK:-$HERE/build}"
FFDIR="$HERE/ffmpeg"
FFARCHIVE=ffmpeg-n8.1-latest-linux64-lgpl-8.1.tar.xz
FFSHA=8f6c71086c0ee82925a8234e81cd22afa3cde14702d3fddcc6c6b337689ae0ef
FFURL="https://github.com/BtbN/FFmpeg-Builds/releases/download/latest/$FFARCHIVE"

mkdir -p "$WORK" "$FFDIR"

# --- Bundled FFmpeg -------------------------------------------------------
if [ ! -f "$FFDIR/$FFARCHIVE" ] || ! echo "$FFSHA  $FFDIR/$FFARCHIVE" | sha256sum -c --quiet - 2>/dev/null; then
  echo "Downloading $FFARCHIVE ..."
  curl -fsSL -o "$FFDIR/$FFARCHIVE" "$FFURL"
fi
echo "$FFSHA  $FFDIR/$FFARCHIVE" | sha256sum -c --quiet -
FFX="$(find "$FFDIR" -maxdepth 1 -type d -name 'ffmpeg-n8.1-*-linux64-lgpl-*' | head -1)"
if [ -z "$FFX" ]; then
  tar -xJf "$FFDIR/$FFARCHIVE" -C "$FFDIR"
  FFX="$(find "$FFDIR" -maxdepth 1 -type d -name 'ffmpeg-n8.1-*-linux64-lgpl-*' | head -1)"
fi
test -x "$FFX/bin/ffmpeg" && test -x "$FFX/bin/ffplay"

# --- Source tarball ---------------------------------------------------------
SRC="$WORK/nesdr-receiver-$VERSION"
rm -rf "$SRC"
mkdir -p "$SRC"
if git -C "$ROOT" rev-parse --git-dir >/dev/null 2>&1; then
  git -C "$ROOT" archive --format=tar HEAD | tar -x -C "$SRC"
  # include uncommitted packaging edits, if any
  (cd "$ROOT" && git ls-files -mo --exclude-standard -z | tar --null -cf - -T -) | tar -x -C "$SRC"
else
  tar -C "$ROOT" --exclude=.git --exclude=build --exclude='build-*' -cf - . | tar -x -C "$SRC"
fi

# --- RPM --------------------------------------------------------------------
if command -v rpmbuild >/dev/null 2>&1; then
  TOP="$WORK/rpmbuild"
  rm -rf "$TOP"
  mkdir -p "$TOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS}
  tar -C "$WORK" -czf "$TOP/SOURCES/nesdr-receiver-$VERSION.tar.gz" "nesdr-receiver-$VERSION"
  cp "$FFDIR/$FFARCHIVE" "$TOP/SOURCES/ffmpeg-linux-lgpl.tar.xz"
  cp "$HERE/nesdr-receiver.spec" "$TOP/SPECS/"
  rpmbuild -bb --nodeps --define "_topdir $TOP" "$TOP/SPECS/nesdr-receiver.spec"
  RPM="$(find "$TOP/RPMS" -name 'nesdr-receiver-*.rpm' | head -1)"
  cp "$RPM" "$OUT/nesdr-receiver-$VERSION-$RELEASE.x86_64.rpm"
  echo "RPM: $OUT/nesdr-receiver-$VERSION-$RELEASE.x86_64.rpm"
else
  echo "rpmbuild not found; skipping RPM" >&2
fi

# --- DEB --------------------------------------------------------------------
rm -rf "$WORK/deb-build"
cmake -S "$SRC" -B "$WORK/deb-build" -DCMAKE_BUILD_TYPE=Release -DNESDR_ASSET_DIR=/usr/lib/nesdr-receiver -DNESDR_ENABLE_RTLSDR=OFF
cmake --build "$WORK/deb-build" --parallel "$(nproc)"

DEBROOT="$WORK/deb/nesdr-receiver_${VERSION}_amd64"
rm -rf "$WORK/deb"
APP="$DEBROOT/usr/lib/nesdr-receiver"
install -d "$APP" "$APP/ffmpeg" "$DEBROOT/usr/bin" "$DEBROOT/usr/lib/udev/rules.d" \
  "$DEBROOT/usr/share/applications" "$DEBROOT/usr/share/doc/nesdr-receiver" "$DEBROOT/DEBIAN"
install -m 0755 "$WORK/deb-build/nesdr-receiver" "$APP/nesdr-receiver"
strip --strip-unneeded "$APP/nesdr-receiver" || true
cp -a "$SRC/assets/fonts" "$SRC/assets/freqdb" "$SRC/assets/civilian_radio" "$APP/"
install -m 0755 "$FFX/bin/ffmpeg" "$APP/ffmpeg/ffmpeg"
install -m 0755 "$FFX/bin/ffplay" "$APP/ffmpeg/ffplay"
install -m 0644 "$HERE/FFMPEG-LICENSE.txt" "$APP/ffmpeg/FFMPEG-LICENSE.txt"
install -m 0644 "$HERE/FFMPEG-SOURCE.txt" "$APP/ffmpeg/FFMPEG-SOURCE.txt"
install -m 0755 "$HERE/nesdr-receiver.sh" "$DEBROOT/usr/bin/nesdr-receiver"
install -m 0644 "$SRC/scripts/linux/99-nesdr-smart-v5.rules" "$DEBROOT/usr/lib/udev/rules.d/99-nesdr-smart-v5.rules"
install -m 0644 "$HERE/nesdr-receiver.desktop" "$DEBROOT/usr/share/applications/nesdr-receiver.desktop"
install -m 0644 "$SRC/README.md" "$DEBROOT/usr/share/doc/nesdr-receiver/README.md"

DEPS="libc6, libstdc++6, libgcc-s1, libglfw3 (>= 3.3) | libglfw3-wayland | libglfw3-x11, libopengl0, librtlsdr0 | librtlsdr2, libusb-1.0-0, libcurl4t64 | libcurl4, libgl1"
cat > "$DEBROOT/DEBIAN/control" <<EOF
Package: nesdr-receiver
Version: $VERSION-$RELEASE
Section: hamradio
Priority: optional
Architecture: amd64
Maintainer: Daniel <dcforemanuk@googlemail.com>
Depends: $DEPS
Installed-Size: $(du -sk --exclude=DEBIAN "$DEBROOT" | cut -f1)
Description: SDR receiver for the Nooelec NESDR SMArt v5
 Cross-platform C++ desktop SDR receiver for the Nooelec NESDR SMArt v5.
 Includes FM/AM/SSB/CW reception, RDS, scanning, DAB/DAB+, DVB-T / Freeview SD
 TV, analogue TV, digital decoders, a frequency database and an RF scanner.
 Bundles the LGPL FFmpeg decoder used for TV playback and the udev rule for
 the NESDR SMArt v5.
EOF
cat > "$DEBROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if command -v udevadm >/dev/null 2>&1; then
  udevadm control --reload-rules >/dev/null 2>&1 || true
  udevadm trigger --subsystem-match=usb >/dev/null 2>&1 || true
fi
exit 0
EOF
cat > "$DEBROOT/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
if [ "$1" = "remove" ] || [ "$1" = "purge" ]; then
  if command -v udevadm >/dev/null 2>&1; then
    udevadm control --reload-rules >/dev/null 2>&1 || true
  fi
fi
exit 0
EOF
chmod 0755 "$DEBROOT/DEBIAN/postinst" "$DEBROOT/DEBIAN/postrm"
find "$DEBROOT" -type d -exec chmod 0755 {} +
dpkg-deb --root-owner-group -Zxz --build "$DEBROOT" "$OUT/nesdr-receiver_${VERSION}_amd64.deb" 2>&1 | tail -3
echo "DEB: $OUT/nesdr-receiver_${VERSION}_amd64.deb"
