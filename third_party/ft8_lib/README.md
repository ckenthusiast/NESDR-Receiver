# ft8_lib (vendored, receive path)

This directory vendors the MIT-licensed FT8/FT4 decoder from
https://github.com/kgoba/ft8_lib (Karlis Goba).

NESDR Receiver uses it only to decode received FT8 audio. The encoder sources
are kept so the test suite can synthesise a known message; the application
itself has no FT8 transmit path.

Kiss FFT symbols in this copy are renamed at compile time so they do not
collide with the Kiss FFT already linked by the DAB backend.
