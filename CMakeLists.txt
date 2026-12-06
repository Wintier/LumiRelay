cmake_minimum_required(VERSION 3.16)
project(LumiRelay VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt5 REQUIRED COMPONENTS Core Gui Widgets Network Xml Test)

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
target_compile_options(lumix_core PRIVATE -Wall -Wextra)

add_executable(lumirelay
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

target_link_libraries(lumirelay PRIVATE
    lumix_core
    Qt5::Widgets
)
target_compile_options(lumirelay PRIVATE -Wall -Wextra)

enable_testing()
add_executable(test_lumix tests/test_lumix.cpp)
target_link_libraries(test_lumix PRIVATE
    lumix_core
    Qt5::Test
)
target_compile_options(test_lumix PRIVATE -Wall -Wextra)
add_test(NAME test_lumix COMMAND test_lumix)

install(TARGETS lumirelay RUNTIME DESTINATION bin)
install(FILES resources/lumirelay.desktop DESTINATION share/applications)
install(FILES resources/icons/lumirelay.svg DESTINATION share/icons/hicolor/scalable/apps)
install(FILES resources/icons/lumirelay-64.png DESTINATION share/icons/hicolor/64x64/apps RENAME lumirelay.png)
install(FILES resources/icons/lumirelay-256.png DESTINATION share/icons/hicolor/256x256/apps RENAME lumirelay.png)
