cmake_minimum_required(VERSION 3.21)

project(langplayer
  VERSION 0.1.15
  DESCRIPTION "Language-learning video player built on Qt Quick and libmpv"
  HOMEPAGE_URL "https://github.com/profile-palash/langplayer-desktop"
  LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

option(LANGPLAYER_BUILD_TESTS "Build the test suite" ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Network OpenGL Qml Quick QuickControls2 TextToSpeech Concurrent Sql)
if(UNIX AND NOT APPLE)
  # Secret Service keychain on Linux (#188) talks over the session D-Bus.
  find_package(Qt6 6.5 REQUIRED COMPONENTS DBus)
endif()
find_package(Mpv 2.0 REQUIRED)
find_package(ZLIB REQUIRED)

qt_standard_project_setup(REQUIRES 6.5)

# ── Core library: every C++ class and every QML file, shared by the app and the tests ──
qt_add_library(langplayer_core STATIC)

set(langplayer_qml
  qml/Main.qml
  qml/Theme.qml
  qml/Icon.qml
  qml/IconButton.qml
  qml/PlainComboBox.qml
  qml/TopBar.qml
  qml/HomeView.qml
  qml/PlayerView.qml
  qml/VideoStage.qml
  qml/ControlBar.qml
  qml/SeekBar.qml
  qml/WordText.qml
  qml/SubtitlePanel.qml
  qml/CueStrip.qml
  qml/TranscriptPanel.qml
  qml/DictionaryPopup.qml
  qml/ModalDim.qml
  qml/HoverPause.qml
  qml/HoverHub.qml
  qml/LearningView.qml
  qml/SignInDialog.qml
  qml/SubtitleSearchDialog.qml
  qml/PodcastDialog.qml
  qml/AsrDialog.qml
  qml/SettingsDialog.qml
  qml/HistoryDialog.qml
  qml/ShortcutsOverlay.qml)
# QML files sit at the module root (next to its qmldir), so they see each other and the singleton.
foreach(file IN LISTS langplayer_qml)
  get_filename_component(name "${file}" NAME)
  set_source_files_properties("${file}" PROPERTIES QT_RESOURCE_ALIAS "${name}")
endforeach()
set_source_files_properties(qml/Theme.qml qml/HoverHub.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(langplayer_core
  URI LangPlayer
  VERSION 1.0
  OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/LangPlayer"
  SOURCES
    src/apppaths.cpp src/apppaths.h
    src/appsettings.cpp src/appsettings.h
    src/archive.cpp src/archive.h
    src/addonhosts.cpp src/addonhosts.h
    src/addonprocess.cpp src/addonprocess.h
    src/network.cpp src/network.h
    src/streamdownload.cpp src/streamdownload.h
    src/asr.cpp src/asr.h
    src/backup.cpp src/backup.h
    src/contextai.cpp src/contextai.h
    src/contextprompt.cpp src/contextprompt.h
    src/googleauth.cpp src/googleauth.h
    src/learning.cpp src/learning.h
    src/wordstore.cpp src/wordstore.h
    src/plugins.cpp src/plugins.h
    src/dictionarypacks.cpp src/dictionarypacks.h
    src/bytesource.cpp src/bytesource.h
    src/cuemodel.cpp src/cuemodel.h
    src/database.cpp src/database.h
    src/secretstore.cpp src/secretstore.h
    src/updatesignature.cpp src/updatesignature.h
    src/languages.cpp src/languages.h
    src/mkvtap.cpp src/mkvtap.h
    src/mpvitem.cpp src/mpvitem.h
    src/mpvnode.cpp src/mpvnode.h
    src/subtitlesearch.cpp src/subtitlesearch.h
    src/randomreader.cpp src/randomreader.h
    src/session.cpp src/session.h
    src/streamregistry.cpp src/streamregistry.h
    src/subtitles.cpp src/subtitles.h
    src/translation.cpp src/translation.h
    src/updatechecker.cpp src/updatechecker.h
  QML_FILES ${langplayer_qml}
  RESOURCES
    resources/langplayer.svg
    resources/langplayer.png
)

target_include_directories(langplayer_core PUBLIC src)
target_link_libraries(langplayer_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::OpenGL Qt6::Qml Qt6::Quick Qt6::QuickControls2
  Qt6::TextToSpeech Qt6::Concurrent Qt6::Sql
  Mpv::Mpv ZLIB::ZLIB)
# OS keychain backends (#188): system services only, no bundled library.
if(WIN32)
  target_link_libraries(langplayer_core PUBLIC advapi32) # Credential Manager
elseif(APPLE)
  target_link_libraries(langplayer_core PUBLIC "-framework Security" "-framework CoreFoundation")
elseif(UNIX)
  target_link_libraries(langplayer_core PUBLIC Qt6::DBus) # Secret Service
endif()
# Signed update metadata (#189): Palash's Ed25519 public key. The
# private key lives only in the LANGPLAYER_UPDATE_SIGNING_KEY Actions
# secret and Palash's backup (docs/update-signing.md).
set(LANGPLAYER_UPDATE_PUBLIC_KEY_HEX "1da970bfac1013707475da13ac3fcfbceefea674399945fdcc20a05666585cc6" CACHE STRING "Ed25519 public key (64 hex chars) for signed update metadata")
if(NOT LANGPLAYER_UPDATE_PUBLIC_KEY_HEX STREQUAL "")
  string(LENGTH "${LANGPLAYER_UPDATE_PUBLIC_KEY_HEX}" _update_key_length)
  if(NOT _update_key_length EQUAL 64
     OR NOT LANGPLAYER_UPDATE_PUBLIC_KEY_HEX MATCHES "^[0-9a-fA-F]+$")
    message(FATAL_ERROR "LANGPLAYER_UPDATE_PUBLIC_KEY_HEX must be 64 hex characters")
  endif()
  target_compile_definitions(langplayer_core PRIVATE
    LANGPLAYER_UPDATE_PUBLIC_KEY_HEX="${LANGPLAYER_UPDATE_PUBLIC_KEY_HEX}")
  message(STATUS "Update metadata signature: required (public key built in)")
else()
  message(STATUS "Update metadata signature: not configured yet (docs/update-signing.md)")
endif()
target_compile_definitions(langplayer_core PUBLIC LANGPLAYER_VERSION="${PROJECT_VERSION}")

# Google Drive backup sign-in needs LangPlayer's Desktop OAuth client secret. It is not kept in the
# source: it comes from -DLANGPLAYER_GOOGLE_CLIENT_SECRET=..., the environment variable of the same
# name, or an untracked file (.google-client-secret in the source tree, used by some package builds,
# or ~/.config/langplayer-build/google-client-secret for local builds). Builds without it still work,
# but Google sign-in for backups cannot finish.
set(LANGPLAYER_GOOGLE_CLIENT_SECRET "" CACHE STRING "Google Desktop OAuth client secret compiled into LangPlayer")
option(LANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET
  "Fail the build when no Google client secret is provided (release packaging)" OFF)
set(_lp_google_secret "${LANGPLAYER_GOOGLE_CLIENT_SECRET}")
if(_lp_google_secret STREQUAL "" AND DEFINED ENV{LANGPLAYER_GOOGLE_CLIENT_SECRET})
  set(_lp_google_secret "$ENV{LANGPLAYER_GOOGLE_CLIENT_SECRET}")
endif()
foreach(_lp_secret_file
    "${CMAKE_CURRENT_SOURCE_DIR}/.google-client-secret"
    "$ENV{HOME}/.config/langplayer-build/google-client-secret")
  if(_lp_google_secret STREQUAL "" AND EXISTS "${_lp_secret_file}")
    file(READ "${_lp_secret_file}" _lp_google_secret)
  endif()
endforeach()
string(STRIP "${_lp_google_secret}" _lp_google_secret)
if(NOT _lp_google_secret STREQUAL "")
  if(NOT _lp_google_secret MATCHES "^[A-Za-z0-9_-]+$")
    message(FATAL_ERROR "LANGPLAYER_GOOGLE_CLIENT_SECRET contains unexpected characters")
  endif()
  target_compile_definitions(langplayer_core PRIVATE LANGPLAYER_GOOGLE_CLIENT_SECRET=${_lp_google_secret})
  message(STATUS "Google client secret: compiled in")
elseif(LANGPLAYER_REQUIRE_GOOGLE_CLIENT_SECRET)
  message(FATAL_ERROR
    "LANGPLAYER_GOOGLE_CLIENT_SECRET is not set, but this is a release packaging build. "
    "Set it (or LANGPLAYER_ALLOW_NO_GOOGLE_SECRET=1 in the packaging script) before building.")
else()
  message(STATUS "Google client secret: not provided; Google backup sign-in will not work")
endif()
unset(_lp_google_secret)
if(MSVC)
  target_compile_options(langplayer_core PUBLIC /W4 /utf-8)
else()
  target_compile_options(langplayer_core PUBLIC -Wall -Wextra)
endif()

# ── The application ──
qt_add_executable(langplayer WIN32 MACOSX_BUNDLE src/main.cpp)
target_link_libraries(langplayer PRIVATE langplayer_core langplayer_coreplugin)

if(WIN32)
  target_sources(langplayer PRIVATE packaging/windows/langplayer.rc)
endif()
if(APPLE)
  set(MACOSX_BUNDLE_ICON_FILE langplayer.icns)
  set(_icns "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/langplayer.icns")
  if(EXISTS "${_icns}")
    target_sources(langplayer PRIVATE "${_icns}")
    set_source_files_properties("${_icns}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  endif()
  set_target_properties(langplayer PROPERTIES
    OUTPUT_NAME LangPlayer
    MACOSX_BUNDLE_GUI_IDENTIFIER io.github.profile_palash.LangPlayer
    MACOSX_BUNDLE_BUNDLE_NAME LangPlayer
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
    MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in")
endif()

# ── Tests ──
if(LANGPLAYER_BUILD_TESTS)
  enable_testing()
  find_package(Qt6 REQUIRED COMPONENTS Test)
  foreach(name subtitles mkvtap httpsource session ui words updatechecker dictionarypacks downloads)
    qt_add_executable(tst_${name} tests/tst_${name}.cpp tests/mkvbuilder.h)
    target_include_directories(tst_${name} PRIVATE src tests)
    target_link_libraries(tst_${name} PRIVATE langplayer_core langplayer_coreplugin Qt6::Test)
    add_test(NAME ${name} COMMAND tst_${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_FORCE_STDERR_LOGGING=1")
  endforeach()
  target_sources(tst_httpsource PRIVATE tests/rangeserver.h)
endif()

# ── Install (Linux / BSD packages; Windows and macOS use the scripts in packaging/) ──
include(GNUInstallDirs)
install(TARGETS langplayer
  BUNDLE DESTINATION .
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(UNIX AND NOT APPLE)
  install(FILES packaging/linux/langplayer.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES resources/langplayer.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
    RENAME io.github.profile_palash.LangPlayer.svg)
  install(FILES packaging/linux/io.github.profile_palash.LangPlayer.metainfo.xml
    DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
  install(FILES resources/langplayer.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
  install(FILES LICENSE THIRD-PARTY-NOTICES.txt EULA.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/langplayer)
endif()
