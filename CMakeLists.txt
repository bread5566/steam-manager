cmake_minimum_required(VERSION 3.16)
project(steam-manager-qt VERSION 0.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Core Gui)
find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)

add_library(steam_manager_core STATIC
    src/crypto.cpp
    src/vdf.cpp
    src/vault.cpp
    src/steam_files.cpp
)

target_include_directories(steam_manager_core PUBLIC src)
target_link_libraries(steam_manager_core PUBLIC
    Qt6::Core
    OpenSSL::Crypto
    ZLIB::ZLIB
)

add_executable(steam-manager-qt
    src/main.cpp
    src/main_window.cpp
)

target_link_libraries(steam-manager-qt PRIVATE
    steam_manager_core
    Qt6::Widgets
    Qt6::Gui
    Qt6::Core
)

add_executable(steam_manager_tests
    tests/test_core.cpp
)

target_link_libraries(steam_manager_tests PRIVATE
    steam_manager_core
)
