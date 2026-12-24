# Prefer a system whisper (Arch: whisper-cpp). Otherwise FetchContent ggerganov/whisper.cpp.
option(LANGPLAYER_FETCH_WHISPER "Download whisper.cpp when no system library is found" ON)

find_path(WHISPER_INCLUDE_DIR whisper.h
  PATHS /usr/include /usr/local/include /app/include
  PATH_SUFFIXES whisper)
find_library(WHISPER_LIBRARY NAMES whisper
  PATHS /usr/lib /usr/local/lib /usr/lib64 /app/lib)

if(WHISPER_INCLUDE_DIR AND WHISPER_LIBRARY)
  # Static libwhisper (Arch whisper-cpp) does not carry its ggml dependencies.
  find_library(GGML_LIBRARY NAMES ggml PATHS /usr/lib /usr/local/lib /usr/lib64 /app/lib)
  find_library(GGML_BASE_LIBRARY NAMES ggml-base PATHS /usr/lib /usr/local/lib /usr/lib64 /app/lib)
  find_library(GGML_CPU_LIBRARY NAMES ggml-cpu PATHS /usr/lib /usr/local/lib /usr/lib64 /app/lib)
  set(_whisper_deps)
  foreach(_lib IN ITEMS GGML_LIBRARY GGML_BASE_LIBRARY GGML_CPU_LIBRARY)
    if(${_lib})
      list(APPEND _whisper_deps "${${_lib}}")
    endif()
  endforeach()
  add_library(whisper UNKNOWN IMPORTED)
  set_target_properties(whisper PROPERTIES
    IMPORTED_LOCATION "${WHISPER_LIBRARY}"
    INTERFACE_INCLUDE_DIRECTORIES "${WHISPER_INCLUDE_DIR}")
  find_package(OpenMP)
  if(OpenMP_CXX_FOUND)
    list(APPEND _whisper_deps OpenMP::OpenMP_CXX)
  endif()
  if(_whisper_deps)
    target_link_libraries(whisper INTERFACE ${_whisper_deps})
  endif()
  message(STATUS "Using system whisper: ${WHISPER_LIBRARY}")
elseif(LANGPLAYER_FETCH_WHISPER)
  include(FetchContent)
  set(WHISPER_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(WHISPER_BUILD_SERVER OFF CACHE BOOL "" FORCE)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
  # whisper.cpp/ggml install() their static libraries, headers and CMake /
  # pkg-config files unconditionally. LangPlayer links them statically, so
  # none of that may land in the install tree: the RPM build fails on
  # unpackaged files and the .deb/pacman packages would ship devel files.
  # EXCLUDE_FROM_ALL (CMake 3.28+) keeps the subproject's install rules out;
  # packaging/linux/build-linux-packages.sh also prunes them as a fallback
  # for older CMake.
  set(_whisper_fetch_args)
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.28)
    set(_whisper_fetch_args EXCLUDE_FROM_ALL)
  endif()
  FetchContent_Declare(whispercpp
    GIT_REPOSITORY https://github.com/ggerganov/whisper.cpp.git
    GIT_TAG v1.7.5
    GIT_SHALLOW TRUE
    ${_whisper_fetch_args})
  FetchContent_MakeAvailable(whispercpp)
  if(NOT TARGET whisper)
    message(FATAL_ERROR "FetchContent whisper.cpp did not create target 'whisper'")
  endif()
  message(STATUS "Using FetchContent whisper.cpp")
else()
  message(FATAL_ERROR "whisper not found. Install whisper-cpp or enable LANGPLAYER_FETCH_WHISPER.")
endif()
