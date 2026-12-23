cmake_minimum_required(VERSION 3.16)
project(nesdr_receiver VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(NESDR_BUILD_GUI "Build the native GUI application" ON)
option(NESDR_BUILD_TESTS "Build the automated test suite" ON)
option(NESDR_ENABLE_RTLSDR "Enable RTL-SDR / NESDR hardware support" ON)
option(NESDR_FETCH_DEPS "Download third-party GUI/audio/JSON dependencies" ON)
set(NESDR_ASSET_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets" CACHE PATH "Directory that holds the bundled freqdb and civilian_radio data at runtime")

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus /EHsc)
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
else()
  add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter)
endif()

find_package(Threads REQUIRED)

# ---------------------------------------------------------------------------
# RTL-SDR (optional). The application still builds without it. Live capture
# needs a connected NESDR; IQ file replay remains available. When the library
# is present it is linked; at runtime the backend can also load it dynamically.
# ---------------------------------------------------------------------------
set(NESDR_HAS_RTLSDR 0)
if(NESDR_ENABLE_RTLSDR)
  find_package(RtlSdr QUIET)
  if(RtlSdr_FOUND)
    set(NESDR_HAS_RTLSDR 1)
    message(STATUS "librtlsdr found: ${RTLSDR_LIBRARY}")
  else()
    message(STATUS "librtlsdr not found - hardware backend will try to load it at runtime")
  endif()
else()
  message(STATUS "RTL-SDR hardware support disabled")
endif()

# ---------------------------------------------------------------------------
# JSON
# ---------------------------------------------------------------------------
include(FetchContent)
if(NESDR_FETCH_DEPS)
  FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  FetchContent_MakeAvailable(nlohmann_json)
else()
  find_package(nlohmann_json REQUIRED)
endif()

# ---------------------------------------------------------------------------
# Core library (portable, no GUI)
# ---------------------------------------------------------------------------
set(NESDR_CORE_SOURCES
  src/util/paths.cpp
  src/util/frequency.cpp
  src/dsp/fft.cpp
  src/dsp/filters.cpp
  src/dsp/demodulator.cpp
  src/dsp/spectrum.cpp
  src/dsp/signal_gen.cpp
  src/dsp/rds.cpp
  src/decode/messages.cpp
  src/decode/cw_decoder.cpp
  src/decode/aprs_decoder.cpp
  src/decode/pocsag_decoder.cpp
  src/decode/rtty_decoder.cpp
  src/decode/adsb_decoder.cpp
  src/decode/ft8_decoder.cpp
  src/decode/decoder_hub.cpp
  src/dsp/cleanup.cpp
  src/scanner/signal_class.cpp
  src/scanner/scan_history.cpp
  src/scanner/band_sweep.cpp
  src/radio/band_plan.cpp
  src/radio/ham_bands.cpp
  src/radio/cb_channels.cpp
  src/scanner/snr_detect.cpp
  src/scanner/seek_scan.cpp
  src/util/recording_name.cpp
  src/util/session_settings.cpp
  src/sdr/rtl_loader.cpp
  src/sdr/rtl_sdr_source.cpp
  src/sdr/simulated_source.cpp
  src/sdr/iq_file_source.cpp
  src/sdr/device_manager.cpp
  src/audio/wav.cpp
  src/record/audio_recorder.cpp
  src/record/iq_recorder.cpp
  src/record/audio_player.cpp
  src/scanner/autotune.cpp
  src/scanner/scanner.cpp
  src/scanner/band_presets.cpp
  src/bookmarks/bookmark_store.cpp
  src/freqdb/http_get.cpp
  src/freqdb/freq_db.cpp
  src/app/radio_engine.cpp
  src/dab/dab_bands.cpp
  src/dab/dab_engine.cpp
  src/civilian/civilian_db.cpp
  src/tv/driver_manager.cpp
  src/tv/dvb_paths.cpp
  src/tv/quick_list.cpp
  src/tv/mpeg_ts.cpp
  src/tv/dvbt_engine.cpp
  src/tv/rtl2832u_usb_dvbt.cpp
  src/tv/win_bda_tuner.cpp
  src/tv/analog_tv.cpp
  src/explorer/rf_explorer_db.cpp
  src/explorer/rf_explorer_engine.cpp
  src/gui/workspace.cpp
)

add_subdirectory(third_party/welle)

add_library(ft8_decode STATIC
  third_party/ft8_lib/ft8/constants.c
  third_party/ft8_lib/ft8/crc.c
  third_party/ft8_lib/ft8/decode.c
  third_party/ft8_lib/ft8/encode.c
  third_party/ft8_lib/ft8/ldpc.c
  third_party/ft8_lib/ft8/message.c
  third_party/ft8_lib/ft8/text.c
  third_party/ft8_lib/fft/kiss_fft.c
  third_party/ft8_lib/fft/kiss_fftr.c
  third_party/ft8_lib/common/monitor.c
)
target_include_directories(ft8_decode PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ft8_lib)
target_compile_definitions(ft8_decode PRIVATE
  kiss_fft_alloc=nesdr_ft8_kiss_fft_alloc
  kiss_fft=nesdr_ft8_kiss_fft
  kiss_fft_stride=nesdr_ft8_kiss_fft_stride
  kiss_fft_cleanup=nesdr_ft8_kiss_fft_cleanup
  kiss_fft_next_fast_size=nesdr_ft8_kiss_fft_next_fast_size
  kiss_fftr_alloc=nesdr_ft8_kiss_fftr_alloc
  kiss_fftr=nesdr_ft8_kiss_fftr
  kiss_fftri=nesdr_ft8_kiss_fftri
)
if(NOT MSVC)
  target_compile_options(ft8_decode PRIVATE -Wno-unused-parameter -Wno-pedantic)
endif()

add_library(nesdr_core STATIC ${NESDR_CORE_SOURCES})
target_include_directories(nesdr_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(nesdr_core PUBLIC Threads::Threads nlohmann_json::nlohmann_json welle_dab ft8_decode)
target_compile_definitions(nesdr_core PUBLIC KISSFFT)
target_compile_definitions(nesdr_core PUBLIC NESDR_HAS_RTLSDR=${NESDR_HAS_RTLSDR})
target_compile_definitions(nesdr_core PUBLIC NESDR_FREQDB_DIR="${NESDR_ASSET_DIR}/freqdb")
target_compile_definitions(nesdr_core PUBLIC NESDR_CIVILIAN_DIR="${NESDR_ASSET_DIR}/civilian_radio")

find_package(CURL QUIET)
if(CURL_FOUND)
  target_compile_definitions(nesdr_core PUBLIC NESDR_HAS_CURL=1)
  target_link_libraries(nesdr_core PUBLIC CURL::libcurl)
endif()

if(NESDR_HAS_RTLSDR)
  target_include_directories(nesdr_core PUBLIC ${RTLSDR_INCLUDE_DIR})
  target_link_libraries(nesdr_core PUBLIC ${RTLSDR_LIBRARY})
endif()

if(WIN32)
  set(LIBUSB_WIN_DIR "/workspace/nesdr-win-build/libusb-win" CACHE PATH "Static libusb-1.0 prefix for MinGW-w64")
  if(EXISTS "${LIBUSB_WIN_DIR}/lib/libusb-1.0.a")
    target_include_directories(nesdr_core PRIVATE "${LIBUSB_WIN_DIR}/include")
    target_compile_definitions(nesdr_core PRIVATE NESDR_HAS_LIBUSB=1)
    target_link_libraries(nesdr_core PUBLIC "${LIBUSB_WIN_DIR}/lib/libusb-1.0.a")
  endif()
  target_link_libraries(nesdr_core PUBLIC winmm winhttp ole32 oleaut32 strmiids uuid shell32 setupapi)
else()
  target_link_libraries(nesdr_core PUBLIC ${CMAKE_DL_LIBS})
endif()

if(UNIX AND NOT APPLE)
  target_link_libraries(nesdr_core PUBLIC m)
  find_package(PkgConfig QUIET)
  if(PkgConfig_FOUND)
    pkg_check_modules(LIBUSB QUIET libusb-1.0)
  endif()
  if(LIBUSB_FOUND)
    target_include_directories(nesdr_core PRIVATE ${LIBUSB_INCLUDE_DIRS})
    target_compile_definitions(nesdr_core PUBLIC NESDR_HAS_LIBUSB=1)
    target_link_libraries(nesdr_core PUBLIC ${LIBUSB_LIBRARIES})
    message(STATUS "libusb-1.0 found: ${LIBUSB_LIBRARIES} (unified Linux DVB-T enabled)")
  else()
    find_path(LIBUSB_INCLUDE_DIR libusb-1.0/libusb.h)
    find_library(LIBUSB_LIBRARY usb-1.0)
    if(LIBUSB_INCLUDE_DIR AND LIBUSB_LIBRARY)
      target_include_directories(nesdr_core PRIVATE ${LIBUSB_INCLUDE_DIR})
      target_compile_definitions(nesdr_core PUBLIC NESDR_HAS_LIBUSB=1)
      target_link_libraries(nesdr_core PUBLIC ${LIBUSB_LIBRARY})
      message(STATUS "libusb-1.0 found: ${LIBUSB_LIBRARY} (unified Linux DVB-T enabled)")
    else()
      message(STATUS "libusb-1.0 not found - Linux DVB-T will use kernel /dev/dvb only")
    endif()
  endif()
endif()

# ---------------------------------------------------------------------------
# GUI
# ---------------------------------------------------------------------------
if(NESDR_BUILD_GUI)
  find_package(OpenGL REQUIRED)

  find_package(glfw3 QUIET)
  if(NOT glfw3_FOUND)
    if(NOT NESDR_FETCH_DEPS)
      message(FATAL_ERROR "GLFW3 not found and NESDR_FETCH_DEPS is OFF")
    endif()
    message(STATUS "System GLFW not found - fetching GLFW 3.4")
    set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw
      GIT_REPOSITORY https://github.com/glfw/glfw.git
      GIT_TAG 3.4
      GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(glfw)
    set(NESDR_GLFW_TARGET glfw)
  else()
    if(TARGET glfw)
      set(NESDR_GLFW_TARGET glfw)
    elseif(TARGET glfw3::glfw)
      set(NESDR_GLFW_TARGET glfw3::glfw)
    else()
      set(NESDR_GLFW_TARGET glfw)
    endif()
  endif()

  if(NOT NESDR_FETCH_DEPS)
    message(FATAL_ERROR "GUI build requires FetchContent for Dear ImGui and miniaudio (or vendor them)")
  endif()

  FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.9
    GIT_SHALLOW TRUE
  )
  FetchContent_MakeAvailable(imgui)

  FetchContent_Declare(miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 0.11.22
    GIT_SHALLOW TRUE
  )
  FetchContent_GetProperties(miniaudio)
  if(NOT miniaudio_POPULATED)
    FetchContent_Populate(miniaudio)
  endif()

  add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
  )
  target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
  target_link_libraries(imgui PUBLIC ${NESDR_GLFW_TARGET} OpenGL::GL)
  if(UNIX AND NOT APPLE)
    target_link_libraries(imgui PUBLIC ${CMAKE_DL_LIBS})
  endif()

  add_library(miniaudio_impl STATIC src/audio/miniaudio_impl.cpp)
  target_include_directories(miniaudio_impl PUBLIC ${miniaudio_SOURCE_DIR})
  target_link_libraries(miniaudio_impl PUBLIC Threads::Threads)
  if(WIN32)
    target_link_libraries(miniaudio_impl PUBLIC winmm ole32)
  else()
    target_link_libraries(miniaudio_impl PUBLIC ${CMAKE_DL_LIBS} m)
  endif()

  add_executable(nesdr-receiver
    src/main.cpp
    src/audio/audio_engine.cpp
    src/gui/theme.cpp
    src/gui/spectrum_view.cpp
    src/gui/main_window.cpp
    src/gui/main_window_dab.cpp
    src/gui/main_window_civilian.cpp
    src/gui/main_window_tv.cpp
    src/gui/main_window_quick.cpp
    src/gui/main_window_explorer.cpp
    src/gui/main_window_workspaces.cpp
    src/gui/main_window_ham.cpp
    src/gui/main_window_cb.cpp
    src/gui/stb_image_impl.cpp
  )
  target_include_directories(nesdr-receiver PRIVATE ${miniaudio_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/third_party)
  target_link_libraries(nesdr-receiver PRIVATE nesdr_core imgui miniaudio_impl OpenGL::GL)
  if(WIN32)
    target_link_libraries(nesdr-receiver PRIVATE opengl32)
  endif()

  add_custom_command(TARGET nesdr-receiver POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:nesdr-receiver>/fonts
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets/fonts
            $<TARGET_FILE_DIR:nesdr-receiver>/fonts
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:nesdr-receiver>/freqdb
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets/freqdb
            $<TARGET_FILE_DIR:nesdr-receiver>/freqdb
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:nesdr-receiver>/civilian_radio
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets/civilian_radio
            $<TARGET_FILE_DIR:nesdr-receiver>/civilian_radio
  )
  install(TARGETS nesdr-receiver RUNTIME DESTINATION bin)
  install(DIRECTORY assets/fonts DESTINATION bin)
  install(DIRECTORY assets/freqdb DESTINATION bin)
  install(DIRECTORY assets/civilian_radio DESTINATION bin)
endif()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(NESDR_BUILD_TESTS)
  enable_testing()
  set(NESDR_TEST_SOURCES
    tests/test_fft.cpp
    tests/test_filters.cpp
    tests/test_demod.cpp
    tests/test_squelch.cpp
    tests/test_autotune.cpp
    tests/test_scanner.cpp
    tests/test_wav.cpp
    tests/test_iq.cpp
    tests/test_bookmarks.cpp
    tests/test_simulated.cpp
    tests/test_rds.cpp
    tests/test_snr.cpp
    tests/test_bands.cpp
    tests/test_session.cpp
    tests/test_decoders.cpp
    tests/test_scan.cpp
    tests/test_cleanup.cpp
    tests/test_freqdb.cpp
    tests/test_dab.cpp
    tests/test_civilian_radio.cpp
    tests/test_hardware.cpp
    tests/test_tv.cpp
    tests/test_quick_list.cpp
    tests/test_rf_explorer.cpp
    tests/test_workspace.cpp
    tests/test_ham.cpp
    tests/test_cb.cpp
    tests/test_rtl2832u_usb_dvbt.cpp
    tests/test_main.cpp
  )
  add_executable(nesdr_tests ${NESDR_TEST_SOURCES})
  target_include_directories(nesdr_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/tests)
  target_link_libraries(nesdr_tests PRIVATE nesdr_core)
  add_test(NAME nesdr_tests COMMAND nesdr_tests)
  set_tests_properties(nesdr_tests PROPERTIES TIMEOUT 120)
endif()

message(STATUS "NESDR Receiver ${PROJECT_VERSION}")
message(STATUS "  GUI:     ${NESDR_BUILD_GUI}")
message(STATUS "  Tests:   ${NESDR_BUILD_TESTS}")
message(STATUS "  RTL-SDR: ${NESDR_HAS_RTLSDR}")
