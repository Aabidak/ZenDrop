cmake_minimum_required(VERSION 3.22)
project(ZenDrop VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Qml
    Quick
    QuickControls2
    Network
    DBus
    Svg
)
find_package(OpenSSL 3.0 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(SQLITE3 REQUIRED IMPORTED_TARGET sqlite3)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11 xfixes)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)

# Generate Wayland wlr-screencopy-unstable-v1 client protocol bindings for event-scoped desktop refraction
find_program(WAYLAND_SCANNER NAMES wayland-scanner REQUIRED)
set(SCREENCOPY_XML "${CMAKE_CURRENT_SOURCE_DIR}/protocols/wlr-screencopy-unstable-v1.xml")
set(SCREENCOPY_HDR "${CMAKE_CURRENT_BINARY_DIR}/wlr-screencopy-unstable-v1-client-protocol.h")
set(SCREENCOPY_SRC "${CMAKE_CURRENT_BINARY_DIR}/wlr-screencopy-unstable-v1-protocol.c")
add_custom_command(
    OUTPUT "${SCREENCOPY_HDR}"
    COMMAND "${WAYLAND_SCANNER}" client-header "${SCREENCOPY_XML}" "${SCREENCOPY_HDR}"
    DEPENDS "${SCREENCOPY_XML}"
    VERBATIM
)
add_custom_command(
    OUTPUT "${SCREENCOPY_SRC}"
    COMMAND "${WAYLAND_SCANNER}" private-code "${SCREENCOPY_XML}" "${SCREENCOPY_SRC}"
    DEPENDS "${SCREENCOPY_XML}"
    VERBATIM
)

# Compile original GPU GLSL solitary refractive water-ripple shader using Qt Shader Baker (qsb)
find_program(QSB_EXECUTABLE NAMES qsb HINTS /usr/lib/qt6/bin /usr/bin REQUIRED)
set(FLUID_SHADER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fluid_wave.frag")
set(FLUID_SHADER_QSB "${CMAKE_CURRENT_BINARY_DIR}/fluid_wave.frag.qsb")
add_custom_command(
    OUTPUT "${FLUID_SHADER_QSB}"
    COMMAND "${QSB_EXECUTABLE}" --glsl "100 es,120,150,300 es,330" --hlsl 50 --msl 12 -o "${FLUID_SHADER_QSB}" "${FLUID_SHADER_SRC}"
    DEPENDS "${FLUID_SHADER_SRC}"
    COMMENT "Compiling ZenDrop GPU refractive water-ripple shader (fluid_wave.frag.qsb)"
    VERBATIM
)
add_custom_target(zendrop_shaders ALL DEPENDS "${FLUID_SHADER_QSB}" "${SCREENCOPY_HDR}")

# Generate Qt Resource (.qrc) bundling QML, icon, and compiled shader
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zendrop.qrc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/zendrop.qrc"
    @ONLY
)

# Shared core static library (used identically by GUI, CLI, and automated tests)
add_library(zendrop_core STATIC
    src/core/Identity.cpp
    src/core/Config.cpp
    src/core/Protocol.cpp
    src/core/SafeFs.cpp
    src/core/Discovery.cpp
    src/core/TransferEngine.cpp
    src/core/Environment.cpp
    src/core/SingleInstance.cpp
    src/ui/QrSvg.cpp
)
target_include_directories(zendrop_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(zendrop_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::DBus
    OpenSSL::SSL
    OpenSSL::Crypto
    PkgConfig::SQLITE3
    PkgConfig::X11
)
target_compile_options(zendrop_core PRIVATE -Wall -Wextra -Wpedantic)

# Unified ZenDrop standalone application & CLI binary
add_executable(zendrop
    src/main.cpp
    src/overlay/OverlayController.cpp
    src/overlay/ScreenSnapshot.cpp
    src/overlay/WaylandOverlayAdapter.cpp
    src/overlay/X11OverlayAdapter.cpp
    src/overlay/CaelestiaThemeAdapter.cpp
    src/ui/AppController.cpp
    src/cli/CliHandler.cpp
    "${SCREENCOPY_SRC}"
    "${CMAKE_CURRENT_BINARY_DIR}/zendrop.qrc"
)
add_dependencies(zendrop zendrop_shaders)
target_include_directories(zendrop PRIVATE
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(zendrop PRIVATE
    zendrop_core
    Qt6::Widgets
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Svg
    PkgConfig::WAYLAND_CLIENT
    ${CMAKE_DL_LIBS}
)
target_compile_options(zendrop PRIVATE -Wall -Wextra)

# Automated unit, crypto, protocol, SafeFs, fuzz, and TLS 1.3 integration tests
enable_testing()
add_executable(zendrop_tests
    tests/test_core.cpp
)
target_link_libraries(zendrop_tests PRIVATE zendrop_core)
target_compile_options(zendrop_tests PRIVATE -Wall -Wextra)
add_test(NAME zendrop_core_suite COMMAND zendrop_tests)

# Standard FHS install rules for native .deb packaging
include(GNUInstallDirs)
install(TARGETS zendrop RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(FILES assets/desktop/io.github.zendrop.ZenDrop.desktop
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES assets/icons/zendrop.svg
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
install(PROGRAMS assets/thunar/install-thunar-action.sh assets/thunar/uninstall-thunar-action.sh
        DESTINATION "${CMAKE_INSTALL_DATADIR}/zendrop/thunar")
