cmake_minimum_required(VERSION 3.16)
project(LumiRelay VERSION 0.1.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt5 5.15 REQUIRED COMPONENTS Core Gui Widgets Network Xml Test)

function(lumirelay_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE
            /W4
            /utf-8
            "/FI${CMAKE_CURRENT_SOURCE_DIR}/src/core/MsvcQt5Compat.h"
        )
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra)
    endif()
endfunction()

add_library(lumix_core STATIC
    src/core/CameraTypes.h
    src/core/CameraDiscovery.h
    src/core/CameraDiscovery.cpp
    src/core/LumixProtocol.h
    src/core/LumixProtocol.cpp
    src/core/MockCameraEngine.h
    src/core/MockCameraEngine.cpp
    src/core/LumixClient.h
    src/core/LumixClient.cpp
    src/core/QrGenerator.h
    src/core/QrGenerator.cpp
    src/web/WebBridgeServer.h
    src/web/WebBridgeServer.cpp
    resources/resources.qrc
)

target_include_directories(lumix_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(lumix_core PUBLIC
    Qt5::Core
    Qt5::Gui
    Qt5::Network
    Qt5::Xml
)
lumirelay_set_warnings(lumix_core)

set(LUMIRELAY_SOURCES
    src/main.cpp
    src/ui/ViewfinderWidget.h
    src/ui/ViewfinderWidget.cpp
    src/ui/ControlPanelWidget.h
    src/ui/ControlPanelWidget.cpp
    src/ui/GalleryWidget.h
    src/ui/GalleryWidget.cpp
    src/ui/PhoneAccessDialog.h
    src/ui/PhoneAccessDialog.cpp
    src/ui/DiagnosticsWidget.h
    src/ui/DiagnosticsWidget.cpp
    src/ui/MainWindow.h
    src/ui/MainWindow.cpp
)

if(WIN32)
    list(APPEND LUMIRELAY_SOURCES resources/lumirelay.rc)
elseif(APPLE)
    set(MACOSX_BUNDLE_ICON_FILE lumirelay.icns)
    set(APP_ICON_MACOSX "${CMAKE_CURRENT_SOURCE_DIR}/resources/icons/lumirelay.icns")
    set_source_files_properties(${APP_ICON_MACOSX} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
    list(APPEND LUMIRELAY_SOURCES ${APP_ICON_MACOSX})
endif()

add_executable(lumirelay WIN32 MACOSX_BUNDLE ${LUMIRELAY_SOURCES})

if(APPLE)
    set_target_properties(lumirelay PROPERTIES
        OUTPUT_NAME "LumiRelay"
        MACOSX_BUNDLE_BUNDLE_NAME "LumiRelay"
        MACOSX_BUNDLE_GUI_IDENTIFIER "org.lumirelay.LumiRelay"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_ICON_FILE "lumirelay.icns"
    )
endif()

target_link_libraries(lumirelay PRIVATE
    lumix_core
    Qt5::Widgets
)
target_compile_definitions(lumirelay PRIVATE LUMIRELAY_VERSION="${PROJECT_VERSION}")
lumirelay_set_warnings(lumirelay)

enable_testing()
add_executable(test_lumix tests/test_lumix.cpp)
target_link_libraries(test_lumix PRIVATE
    lumix_core
    Qt5::Test
)
lumirelay_set_warnings(test_lumix)
add_test(NAME test_lumix COMMAND test_lumix)

if(UNIX AND NOT APPLE)
    install(TARGETS lumirelay RUNTIME DESTINATION bin)
    install(FILES resources/lumirelay.desktop DESTINATION share/applications)
    install(FILES resources/icons/lumirelay.svg DESTINATION share/icons/hicolor/scalable/apps)
    install(FILES resources/icons/lumirelay-64.png DESTINATION share/icons/hicolor/64x64/apps RENAME lumirelay.png)
    install(FILES resources/icons/lumirelay-256.png DESTINATION share/icons/hicolor/256x256/apps RENAME lumirelay.png)
endif()
