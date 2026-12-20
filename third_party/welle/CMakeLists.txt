# Standalone welle.io DAB/DAB+ backend (commit 13563f4), no Qt and no system
# FFTW, FAAD2, or mpg123. Sources live beside this file.
set(WELLE_ROOT ${CMAKE_CURRENT_SOURCE_DIR})

set(WELLE_BACKEND_SOURCES
  ${WELLE_ROOT}/src/backend/charsets.cpp
  ${WELLE_ROOT}/src/backend/coarse-frequency.cpp
  ${WELLE_ROOT}/src/backend/dab-audio.cpp
  ${WELLE_ROOT}/src/backend/dab-constants.cpp
  ${WELLE_ROOT}/src/backend/dab_decoder.cpp
  ${WELLE_ROOT}/src/backend/dabplus_decoder.cpp
  ${WELLE_ROOT}/src/backend/decoder_adapter.cpp
  ${WELLE_ROOT}/src/backend/eep-protection.cpp
  ${WELLE_ROOT}/src/backend/ensemble_wait.cpp
  ${WELLE_ROOT}/src/backend/fib-processor.cpp
  ${WELLE_ROOT}/src/backend/fic-handler.cpp
  ${WELLE_ROOT}/src/backend/freq-interleaver.cpp
  ${WELLE_ROOT}/src/backend/frequency-shifter.cpp
  ${WELLE_ROOT}/src/backend/mot-carousel.cpp
  ${WELLE_ROOT}/src/backend/mot_manager.cpp
  ${WELLE_ROOT}/src/backend/mp2_scf_crc.cpp
  ${WELLE_ROOT}/src/backend/msc-handler.cpp
  ${WELLE_ROOT}/src/backend/ofdm-decoder.cpp
  ${WELLE_ROOT}/src/backend/ofdm-processor.cpp
  ${WELLE_ROOT}/src/backend/packet-decoder.cpp
  ${WELLE_ROOT}/src/backend/pad_decoder.cpp
  ${WELLE_ROOT}/src/backend/phasereference.cpp
  ${WELLE_ROOT}/src/backend/phasetable.cpp
  ${WELLE_ROOT}/src/backend/protTables.cpp
  ${WELLE_ROOT}/src/backend/radio-receiver.cpp
  ${WELLE_ROOT}/src/backend/spi-decoder.cpp
  ${WELLE_ROOT}/src/backend/tii-decoder.cpp
  ${WELLE_ROOT}/src/backend/tools.cpp
  ${WELLE_ROOT}/src/backend/uep-protection.cpp
  ${WELLE_ROOT}/src/backend/viterbi.cpp
)

# Explicit mpg123 list. A glob would pull ARM, Altivec, and SSE assembly.
set(WELLE_MPG123_SOURCES
  ${WELLE_ROOT}/src/libs/mpg123/compat.c
  ${WELLE_ROOT}/src/libs/mpg123/compat_str.c
  ${WELLE_ROOT}/src/libs/mpg123/parse.c
  ${WELLE_ROOT}/src/libs/mpg123/frame.c
  ${WELLE_ROOT}/src/libs/mpg123/format.c
  ${WELLE_ROOT}/src/libs/mpg123/dct64.c
  ${WELLE_ROOT}/src/libs/mpg123/equalizer.c
  ${WELLE_ROOT}/src/libs/mpg123/id3.c
  ${WELLE_ROOT}/src/libs/mpg123/icy.c
  ${WELLE_ROOT}/src/libs/mpg123/icy2utf8.c
  ${WELLE_ROOT}/src/libs/mpg123/optimize.c
  ${WELLE_ROOT}/src/libs/mpg123/readers.c
  ${WELLE_ROOT}/src/libs/mpg123/tabinit.c
  ${WELLE_ROOT}/src/libs/mpg123/libmpg123.c
  ${WELLE_ROOT}/src/libs/mpg123/index.c
  ${WELLE_ROOT}/src/libs/mpg123/layer1.c
  ${WELLE_ROOT}/src/libs/mpg123/layer2.c
  ${WELLE_ROOT}/src/libs/mpg123/layer3.c
  ${WELLE_ROOT}/src/libs/mpg123/dither.c
  ${WELLE_ROOT}/src/libs/mpg123/feature.c
  ${WELLE_ROOT}/src/libs/mpg123/synth.c
  ${WELLE_ROOT}/src/libs/mpg123/synth_real.c
  ${WELLE_ROOT}/src/libs/mpg123/ntom.c
  ${WELLE_ROOT}/src/libs/mpg123/synth_8bit.c
  ${WELLE_ROOT}/src/libs/mpg123/synth_s32.c
  ${WELLE_ROOT}/src/libs/mpg123/stringbuf.c
)

file(GLOB WELLE_FAAD_SOURCES ${WELLE_ROOT}/src/libs/faad2/libfaad/*.c)

add_library(welle_dab STATIC
  ${WELLE_BACKEND_SOURCES}
  ${WELLE_ROOT}/src/various/channels.cpp
  ${WELLE_ROOT}/src/various/fft.cpp
  ${WELLE_ROOT}/src/various/profiling.cpp
  ${WELLE_ROOT}/src/input/raw_file.cpp
  ${WELLE_ROOT}/src/input/null_device.cpp
  ${WELLE_ROOT}/src/input/rational_resampler.cpp
  ${WELLE_ROOT}/src/input/software_agc.cpp
  ${WELLE_ROOT}/src/libs/kiss_fft/kiss_fft.c
  ${WELLE_ROOT}/src/libs/fec/decode_rs_char.c
  ${WELLE_ROOT}/src/libs/fec/init_rs_char.c
  ${WELLE_FAAD_SOURCES}
  ${WELLE_MPG123_SOURCES}
)

set_target_properties(welle_dab PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON C_EXTENSIONS ON)
target_compile_definitions(welle_dab PUBLIC KISSFFT)
target_compile_definitions(welle_dab PRIVATE OPT_GENERIC DABLIN_AAC_FAAD2 HAVE_CONFIG_H _USE_MATH_DEFINES)
if(MSVC)
  target_compile_definitions(welle_dab PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
  target_compile_options(welle_dab PRIVATE /utf-8)
endif()

target_include_directories(welle_dab PUBLIC
  ${WELLE_ROOT}/src
  ${WELLE_ROOT}/src/backend
  ${WELLE_ROOT}/src/input
  ${WELLE_ROOT}/src/various
  ${WELLE_ROOT}/src/libs/kiss_fft
)
target_include_directories(welle_dab PRIVATE
  ${WELLE_ROOT}/src/libs/kiss_fft
  ${WELLE_ROOT}/src/libs/mpg123
  ${WELLE_ROOT}/src/libs/fec
  ${WELLE_ROOT}/src/libs/faad2
  ${WELLE_ROOT}/src/libs/faad2/include
  ${WELLE_ROOT}/src/libs/faad2/libfaad
  ${WELLE_ROOT}/src/libs/faad2/libfaad/codebook
)

find_package(Threads REQUIRED)
target_link_libraries(welle_dab PUBLIC Threads::Threads)
if(UNIX AND NOT APPLE)
  target_link_libraries(welle_dab PUBLIC m)
endif()
