cmake_minimum_required(VERSION 3.16)
project(KoikatsuLauncher VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Network Xml Svg)

add_executable(KoikatsuLauncher
    src/main.cpp
    src/AppConfig.h
    src/AppConfig.cpp
    src/GameDetector.h
    src/GameDetector.cpp
    src/SetupXml.h
    src/SetupXml.cpp
    src/WineManager.h
    src/WineManager.cpp
    src/DesktopInstaller.h
    src/DesktopInstaller.cpp
    src/MainWindow.h
    src/MainWindow.cpp
    src/SetupWizard.h
    src/SetupWizard.cpp
    src/StyleSheet.h
    resources/resources.qrc
)

target_link_libraries(KoikatsuLauncher PRIVATE
    Qt6::Widgets
    Qt6::Network
    Qt6::Xml
    Qt6::Svg
    ${CMAKE_DL_LIBS}
)

target_compile_options(KoikatsuLauncher PRIVATE
    -Wall -Wextra -Wpedantic
)

include(GNUInstallDirs)
install(TARGETS KoikatsuLauncher
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES resources/icons/koikatsu-launcher.png
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps
    RENAME koikatsu-launcher.png
)
