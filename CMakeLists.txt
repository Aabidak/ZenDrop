cmake_minimum_required(VERSION 3.22)
project(ZenDrop VERSION 1.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

include(GNUInstallDirs)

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
find_package(OpenSSL REQUIRED)
if(OPENSSL_VERSION VERSION_LESS "3.0")
    message(FATAL_ERROR "ZenDrop requires OpenSSL >= 3.0 (found ${OPENSSL_VERSION})")
endif()
find_package(ZLIB REQUIRED)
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

# Compile GPU GLSL shaders (separable Gaussian frosted-glass + solitary refractive water-ripple) via Qt Shader Baker (qsb)
find_package(Qt6 QUIET COMPONENTS ShaderTools)
if(TARGET Qt6::qsb)
    get_target_property(QSB_EXECUTABLE Qt6::qsb IMPORTED_LOCATION)
endif()
if(NOT QSB_EXECUTABLE)
    find_program(QSB_EXECUTABLE
        NAMES qsb qsb-qt6
        HINTS
            "/usr/lib/${CMAKE_LIBRARY_ARCHITECTURE}/qt6/bin"
            /usr/lib/x86_64-linux-gnu/qt6/bin
            /usr/lib/aarch64-linux-gnu/qt6/bin
            /usr/lib64/qt6/bin
            /usr/lib/qt6/bin
            /usr/libexec/qt6
            /usr/bin
        REQUIRED
    )
endif()
set(FLUID_SHADER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fluid_wave.frag")
set(FLUID_SHADER_QSB "${CMAKE_CURRENT_BINARY_DIR}/fluid_wave.frag.qsb")
set(BLUR_SHADER_SRC "${CMAKE_CURRENT_SOURCE_DIR}/shaders/gaussian_blur.frag")
set(BLUR_SHADER_QSB "${CMAKE_CURRENT_BINARY_DIR}/gaussian_blur.frag.qsb")

add_custom_command(
    OUTPUT "${FLUID_SHADER_QSB}"
    COMMAND "${QSB_EXECUTABLE}" --glsl "100 es,120,150,300 es,330" --hlsl 50 --msl 12 -o "${FLUID_SHADER_QSB}" "${FLUID_SHADER_SRC}"
    DEPENDS "${FLUID_SHADER_SRC}"
    COMMENT "Compiling ZenDrop GPU refractive water-ripple shader (fluid_wave.frag.qsb)"
    VERBATIM
)
add_custom_command(
    OUTPUT "${BLUR_SHADER_QSB}"
    COMMAND "${QSB_EXECUTABLE}" --glsl "100 es,120,150,300 es,330" --hlsl 50 --msl 12 -o "${BLUR_SHADER_QSB}" "${BLUR_SHADER_SRC}"
    DEPENDS "${BLUR_SHADER_SRC}"
    COMMENT "Compiling ZenDrop GPU separable Gaussian frosted-glass shader (gaussian_blur.frag.qsb)"
    VERBATIM
)
add_custom_target(zendrop_shaders ALL DEPENDS "${FLUID_SHADER_QSB}" "${BLUR_SHADER_QSB}" "${SCREENCOPY_HDR}")

# Generate Qt Resource (.qrc) bundling QML, brand icons, and precompiled QSB shaders (packaged inside lazy UI module)
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/src/zendrop.qrc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/zendrop.qrc"
    @ONLY
)

# Shared core static library (used identically by lightweight background receiver, GUI, CLI, and automated tests)
add_library(zendrop_core STATIC
    src/core/Identity.cpp
    src/core/Config.cpp
    src/core/Protocol.cpp
    src/core/SafeFs.cpp
    src/core/Discovery.cpp
    src/core/TransferEngine.cpp
    src/core/WormholeEngine.cpp
    src/core/LocalWormholeServer.cpp
    src/core/Environment.cpp
    src/core/SingleInstance.cpp
    src/core/SoundEngine.cpp
    src/core/zendrop_sounds.qrc
    src/desktop/FileManagerAdapter.cpp
    src/overlay/CaelestiaThemeAdapter.cpp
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
    ZLIB::ZLIB
    PkgConfig::SQLITE3
    PkgConfig::X11
    PkgConfig::WAYLAND_CLIENT
    ${CMAKE_DL_LIBS}
)
target_compile_options(zendrop_core PRIVATE -Wall -Wextra -Wpedantic)

# Lightweight ZenDrop background receiver, single-instance controller & CLI binary
# (Deliberately excludes Qt6::Qml, Qt6::Quick, Qt6::QuickControls2, Qt6::Widgets, Qt6::Svg!)
add_executable(zendrop
    src/main.cpp
    src/overlay/IOverlayHost.h
    src/overlay/WorkerOverlayHost.cpp
    src/ui/AppController.cpp
    src/ui/SniTrayIcon.cpp
    src/cli/CliHandler.cpp
)
set_target_properties(zendrop PROPERTIES ENABLE_EXPORTS ON)
target_compile_definitions(zendrop PRIVATE
    ZENDROP_INSTALL_LIBDIR="${CMAKE_INSTALL_LIBDIR}"
)
target_link_libraries(zendrop PRIVATE
    zendrop_core
    ${CMAKE_DL_LIBS}
)
target_compile_options(zendrop PRIVATE -Wall -Wextra)

# Event-driven lazy-loaded Qt Quick / QML / GPU shader UI plugin (`libzendrop_ui.so`)
add_library(zendrop_ui MODULE
    src/ui/UiPlugin.cpp
    src/overlay/OverlayController.cpp
    src/overlay/ScreenSnapshot.cpp
    src/overlay/WaylandOverlayAdapter.cpp
    src/overlay/X11OverlayAdapter.cpp
    "${SCREENCOPY_SRC}"
    "${CMAKE_CURRENT_BINARY_DIR}/zendrop.qrc"
)
add_dependencies(zendrop_ui zendrop_shaders)
set_target_properties(zendrop_ui PROPERTIES
    PREFIX "lib"
    OUTPUT_NAME "zendrop_ui"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
)
target_include_directories(zendrop_ui PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(zendrop_ui PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::DBus
    Qt6::Svg
    PkgConfig::X11
    PkgConfig::WAYLAND_CLIENT
)
target_compile_options(zendrop_ui PRIVATE -Wall -Wextra)

# Automated unit, crypto, protocol, SafeFs, fuzz, and TLS 1.3 integration tests
enable_testing()
add_executable(zendrop_tests
    tests/test_core.cpp
)
target_compile_definitions(zendrop_tests PRIVATE
    ZENDROP_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(zendrop_tests PRIVATE zendrop_core)
target_compile_options(zendrop_tests PRIVATE -Wall -Wextra)
add_test(NAME zendrop_core_suite COMMAND zendrop_tests)

# Standard FHS install rules for native .deb & AppStream packaging
install(TARGETS zendrop RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(TARGETS zendrop_ui LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}/zendrop")
install(FILES assets/desktop/io.github.zendrop.ZenDrop.desktop
        DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES assets/metainfo/io.github.zendrop.ZenDrop.metainfo.xml
        DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo")
install(FILES assets/icons/zendrop.svg assets/icons/io.github.zendrop.ZenDrop.svg
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps")
install(FILES assets/icons/io.github.zendrop.ZenDrop-symbolic.svg
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/symbolic/apps")
foreach(ICON_SZ IN ITEMS 16 24 32 48 64 128 256 512)
    install(FILES
        "assets/icons/hicolor/${ICON_SZ}x${ICON_SZ}/apps/io.github.zendrop.ZenDrop.png"
        "assets/icons/hicolor/${ICON_SZ}x${ICON_SZ}/apps/zendrop.png"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${ICON_SZ}x${ICON_SZ}/apps")
endforeach()
install(PROGRAMS assets/thunar/install-thunar-action.sh assets/thunar/uninstall-thunar-action.sh
        DESTINATION "${CMAKE_INSTALL_DATADIR}/zendrop/thunar")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/docs/man/zendrop.1")
    install(FILES docs/man/zendrop.1 DESTINATION "${CMAKE_INSTALL_MANDIR}/man1")
endif()
install(FILES README.md PRIVACY.md SECURITY.md THIRD_PARTY_NOTICES.md
        DESTINATION "${CMAKE_INSTALL_DATADIR}/doc/zendrop")
