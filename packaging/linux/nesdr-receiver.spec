%global debug_package %{nil}
%global _build_id_links none
%global appdir /usr/lib/nesdr-receiver

Name:           nesdr-receiver
Version:        1.0.33
Release:        1%{?dist}
Summary:        SDR receiver for the Nooelec NESDR SMArt v5

License:        LicenseRef-NESDR-Receiver AND LGPL-3.0-or-later AND GPL-2.0-or-later
URL:            https://github.com/ckenthusiast/NESDR-Receiver
Source0:        %{name}-%{version}.tar.gz
Source1:        ffmpeg-linux-lgpl.tar.xz

BuildRequires:  cmake >= 3.16
BuildRequires:  gcc-c++
BuildRequires:  make
BuildRequires:  pkgconf-pkg-config
BuildRequires:  glfw-devel
BuildRequires:  libglvnd-devel
BuildRequires:  libcurl-devel
BuildRequires:  libusb1-devel
BuildRequires:  alsa-lib-devel
BuildRequires:  pulseaudio-libs-devel
BuildRequires:  tar
BuildRequires:  xz

Requires:       glfw
Requires:       rtl-sdr
Requires:       libusb1
Requires:       libcurl
Requires:       libglvnd-opengl

%description
Cross-platform C++ desktop SDR receiver for the Nooelec NESDR SMArt v5.
Includes FM/AM/SSB/CW reception, RDS, scanning, DAB/DAB+, DVB-T / Freeview SD
TV, analogue TV, digital decoders, a frequency database and an RF scanner.
This package bundles the LGPL FFmpeg decoder used for TV playback and the
udev rule for the NESDR SMArt v5.

%prep
%setup -q
mkdir -p ffmpeg-bundle
tar -xJf %{SOURCE1} -C ffmpeg-bundle --strip-components=1

%build
cmake -S . -B build-rpm -DCMAKE_BUILD_TYPE=Release \
  -DNESDR_ASSET_DIR=%{appdir} -DNESDR_ENABLE_RTLSDR=OFF
cmake --build build-rpm --parallel %{?_smp_build_ncpus}

%install
install -d %{buildroot}%{appdir}
install -m 0755 build-rpm/nesdr-receiver %{buildroot}%{appdir}/nesdr-receiver
cp -a assets/fonts assets/freqdb assets/civilian_radio %{buildroot}%{appdir}/
install -d %{buildroot}%{appdir}/ffmpeg
install -m 0755 ffmpeg-bundle/bin/ffmpeg %{buildroot}%{appdir}/ffmpeg/ffmpeg
install -m 0755 ffmpeg-bundle/bin/ffplay %{buildroot}%{appdir}/ffmpeg/ffplay
install -d %{buildroot}%{_bindir}
install -m 0755 packaging/linux/nesdr-receiver.sh %{buildroot}%{_bindir}/nesdr-receiver
install -d %{buildroot}/usr/lib/udev/rules.d
install -m 0644 scripts/linux/99-nesdr-smart-v5.rules %{buildroot}/usr/lib/udev/rules.d/99-nesdr-smart-v5.rules
install -d %{buildroot}%{_datadir}/applications
install -m 0644 packaging/linux/nesdr-receiver.desktop %{buildroot}%{_datadir}/applications/nesdr-receiver.desktop
install -d %{buildroot}%{appdir}/ffmpeg
install -m 0644 packaging/linux/FFMPEG-LICENSE.txt %{buildroot}%{appdir}/ffmpeg/FFMPEG-LICENSE.txt
install -m 0644 packaging/linux/FFMPEG-SOURCE.txt %{buildroot}%{appdir}/ffmpeg/FFMPEG-SOURCE.txt

%post
if [ -x /usr/bin/udevadm ] || [ -x /bin/udevadm ]; then
  udevadm control --reload-rules >/dev/null 2>&1 || :
  udevadm trigger --subsystem-match=usb >/dev/null 2>&1 || :
fi
exit 0

%postun
if [ $1 -eq 0 ]; then
  if [ -x /usr/bin/udevadm ] || [ -x /bin/udevadm ]; then
    udevadm control --reload-rules >/dev/null 2>&1 || :
  fi
fi
exit 0

%files
%doc README.md
%{_bindir}/nesdr-receiver
%{appdir}/
/usr/lib/udev/rules.d/99-nesdr-smart-v5.rules
%{_datadir}/applications/nesdr-receiver.desktop

%changelog
* Wed Dec 23 2026 Daniel <dcforemanuk@googlemail.com> - 1.0.33-1
- Add a dedicated CB dashboard for UK/EU and US/NA 27 MHz channels, separate from HAM

* Wed Dec 23 2026 Daniel <dcforemanuk@googlemail.com> - 1.0.32-1
- Recordings: add Download WAV so a copy can be saved without moving the original

* Wed Dec 23 2026 Daniel <dcforemanuk@googlemail.com> - 1.0.31-1
- Add a dedicated HAM radio workspace for amateur HF, VHF and UHF reception

* Wed Dec 23 2026 Daniel <dcforemanuk@googlemail.com> - 1.0.30-1
- Linux DAB/DAB+: read IQ in blocks so the decoder keeps up with 2.048 MS/s and ensembles lock

* Wed Dec 23 2026 Daniel <dcforemanuk@googlemail.com> - 1.0.29-1
- Linux TV: create the ffmpeg pipes before the video/audio readers start; send unused ffmpeg outputs to /dev/null

* Wed Dec 23 2026 Daniel <dcforemanuk@googlemail.com> - 1.0.28-1
- Linux TV: decode only the selected service video and audio PIDs so picture and sound match

* Wed Dec 23 2026 Daniel <dcforemanuk@googlemail.com> - 1.0.25-1
- Enable unified userspace libusb-1.0 DVB-T driver on Linux (fixes multiplex lock)
- Add +/-166.667 kHz DVB-T offset retries and increase kernel /dev/dvb fallback timeout

* Wed Dec 23 2026 Daniel <dcforemanuk@googlemail.com> - 1.0.24-1
- v24 source; bundled LGPL FFmpeg/ffplay for TV playback; NESDR udev rule
