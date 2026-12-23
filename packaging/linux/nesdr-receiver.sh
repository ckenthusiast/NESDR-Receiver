#!/bin/sh
# NESDR Receiver launcher.
# Puts the bundled FFmpeg decoder (ffmpeg, ffplay) first on PATH so DVB-T /
# Freeview TV playback works without installing FFmpeg separately.
NESDR_LIBDIR=/usr/lib/nesdr-receiver
if [ -x "$NESDR_LIBDIR/ffmpeg/ffmpeg" ]; then
  PATH="$NESDR_LIBDIR/ffmpeg:$PATH"
  export PATH
fi
exec "$NESDR_LIBDIR/nesdr-receiver" "$@"
