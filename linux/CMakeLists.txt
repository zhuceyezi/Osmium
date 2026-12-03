cmake_minimum_required(VERSION 3.22)
project(OsmiumLinux VERSION 1.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Widgets Network WebSockets DBus)
find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
find_package(MbedTLS 3.6...<4 REQUIRED CONFIG
    HINTS /usr/lib/mbedtls3/cmake/MbedTLS)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavcodec libavutil libswscale)
pkg_check_modules(QRENCODE REQUIRED IMPORTED_TARGET libqrencode)

set(REPO "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(MOBILE "${REPO}/mobile/android/app/src/main/cpp")
add_executable(osmium
    main.cpp
    AccountApi.cpp
    DesktopIntegration.cpp
    DesktopShell.cpp
    DesktopShell.qrc
    EmailLoginDialog.cpp
    OAuthLoginDialog.cpp
    QrLoginDialog.cpp
    Signaling.cpp
    MediaSession.cpp
    ControllerView.cpp
    PortalSession.cpp
    VideoCapture.cpp
    "${MOBILE}/MobileCrypto.cpp"
    "${MOBILE}/MobileTransport.cpp"
    "${MOBILE}/VideoReassembler.cpp"
)
set_target_properties(osmium PROPERTIES OUTPUT_NAME osmium-remote)
target_include_directories(osmium PRIVATE
    compat "${MOBILE}" "${REPO}/native/osmium-engine/include")
target_link_libraries(osmium PRIVATE
    Qt6::Widgets Qt6::Network Qt6::WebSockets Qt6::DBus
    Threads::Threads MbedTLS::mbedcrypto PkgConfig::PIPEWIRE PkgConfig::FFMPEG PkgConfig::QRENCODE)

include(GNUInstallDirs)
install(TARGETS osmium RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES io.github.OsmiumRemote.Osmium.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES "${REPO}/assets/osmium_logo.svg"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps"
    RENAME io.github.OsmiumRemote.Osmium.svg)
install(FILES "${REPO}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/osmium-remote")
install(FILES "${REPO}/assets/licenses/FluentSystemIcons-LICENSE.txt"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/osmium-remote")
