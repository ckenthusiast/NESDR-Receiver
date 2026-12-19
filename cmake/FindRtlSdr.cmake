# FindRtlSdr.cmake - locate librtlsdr headers and library when installed.
# Sets:
#   RtlSdr_FOUND
#   RTLSDR_INCLUDE_DIR
#   RTLSDR_LIBRARY
#   RtlSdr::RtlSdr imported target

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(PC_RTLSDR QUIET librtlsdr)
endif()

find_path(RTLSDR_INCLUDE_DIR
  NAMES rtl-sdr.h
  HINTS ${PC_RTLSDR_INCLUDE_DIRS}
  PATHS
    /usr/include
    /usr/local/include
    /opt/homebrew/include
    "$ENV{ProgramFiles}/rtlsdr/include"
    "$ENV{ProgramFiles}/PothosSDR/include"
)

find_library(RTLSDR_LIBRARY
  NAMES rtlsdr librtlsdr rtlsdr.dll
  HINTS ${PC_RTLSDR_LIBRARY_DIRS}
  PATHS
    /usr/lib
    /usr/local/lib
    /usr/lib/x86_64-linux-gnu
    /opt/homebrew/lib
    "$ENV{ProgramFiles}/rtlsdr/lib"
    "$ENV{ProgramFiles}/PothosSDR/lib"
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(RtlSdr
  REQUIRED_VARS RTLSDR_LIBRARY RTLSDR_INCLUDE_DIR
)

if(RtlSdr_FOUND AND NOT TARGET RtlSdr::RtlSdr)
  add_library(RtlSdr::RtlSdr UNKNOWN IMPORTED)
  set_target_properties(RtlSdr::RtlSdr PROPERTIES
    IMPORTED_LOCATION "${RTLSDR_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${RTLSDR_INCLUDE_DIR}"
  )
endif()

mark_as_advanced(RTLSDR_INCLUDE_DIR RTLSDR_LIBRARY)
