# FindMpv
# -------
# Finds libmpv and defines the imported target Mpv::Mpv.
#
# Search order: pkg-config (Linux, macOS/Homebrew, MSYS2), then MPV_ROOT (a folder with
# include/mpv/client.h and the library, e.g. an extracted "mpv-dev" archive on Windows).
#
# Result variables: Mpv_FOUND, Mpv_VERSION (the client API version, e.g. "2.2").

find_package(PkgConfig QUIET)
if(PKG_CONFIG_FOUND)
  pkg_check_modules(PC_MPV QUIET mpv)
endif()

find_path(MPV_INCLUDE_DIR
  NAMES mpv/client.h
  HINTS ${MPV_ROOT} $ENV{MPV_ROOT} ${PC_MPV_INCLUDE_DIRS}
  PATH_SUFFIXES include)

find_library(MPV_LIBRARY
  NAMES mpv libmpv mpv-2 libmpv-2 libmpv.dll.a
  HINTS ${MPV_ROOT} $ENV{MPV_ROOT} ${PC_MPV_LIBRARY_DIRS}
  PATH_SUFFIXES lib lib64 .)

if(MPV_INCLUDE_DIR AND EXISTS "${MPV_INCLUDE_DIR}/mpv/client.h")
  file(STRINGS "${MPV_INCLUDE_DIR}/mpv/client.h" _mpv_version_line
    REGEX "^#define MPV_CLIENT_API_VERSION")
  string(REGEX MATCH "MPV_MAKE_VERSION\\(([0-9]+), *([0-9]+)\\)" _mpv_match "${_mpv_version_line}")
  if(_mpv_match)
    set(Mpv_VERSION "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}")
  endif()
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Mpv
  REQUIRED_VARS MPV_LIBRARY MPV_INCLUDE_DIR
  VERSION_VAR Mpv_VERSION)

if(Mpv_FOUND AND NOT TARGET Mpv::Mpv)
  add_library(Mpv::Mpv UNKNOWN IMPORTED)
  set_target_properties(Mpv::Mpv PROPERTIES
    IMPORTED_LOCATION "${MPV_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${MPV_INCLUDE_DIR}")
endif()

mark_as_advanced(MPV_INCLUDE_DIR MPV_LIBRARY)
