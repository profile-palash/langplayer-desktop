# Prefer a system whisper (Arch: whisper-cpp). Otherwise FetchContent ggerganov/whisper.cpp.
option(LANGPLAYER_FETCH_WHISPER "Download whisper.cpp when no system library is found" ON)

find_path(WHISPER_INCLUDE_DIR whisper.h
  PATHS /usr/include /usr/local/include
  PATH_SUFFIXES whisper)
find_library(WHISPER_LIBRARY NAMES whisper
  PATHS /usr/lib /usr/local/lib /usr/lib64)

if(WHISPER_INCLUDE_DIR AND WHISPER_LIBRARY)
  add_library(whisper UNKNOWN IMPORTED)
  set_target_properties(whisper PROPERTIES
    IMPORTED_LOCATION "${WHISPER_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${WHISPER_INCLUDE_DIR}")
  message(STATUS "Using system whisper: ${WHISPER_LIBRARY}")
elseif(LANGPLAYER_FETCH_WHISPER)
  include(FetchContent)
  set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  FetchContent_Declare(whispercpp
    GIT_REPOSITORY https://github.com/ggerganov/whisper.cpp.git
    GIT_TAG v1.7.5
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(whispercpp)
  if(NOT TARGET whisper)
    message(FATAL_ERROR "FetchContent whisper.cpp did not create target 'whisper'")
  endif()
  message(STATUS "Using FetchContent whisper.cpp")
else()
  message(FATAL_ERROR "whisper not found. Install whisper-cpp or enable LANGPLAYER_FETCH_WHISPER.")
endif()
