cmake_minimum_required(VERSION 3.20)
project(soundcloud_discord_rpc VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(COMMON_SOURCES
    src/common.cpp
    src/discord_ipc.cpp
    src/resolver.cpp
    src/main.cpp
)

if(WIN32)
    add_executable(soundcloud-rpc
        ${COMMON_SOURCES}
        src/http_win.cpp
        src/media_win.cpp
        src/discord_ipc_win.cpp
    )
    target_include_directories(soundcloud-rpc PRIVATE src third_party)
    target_compile_definitions(soundcloud-rpc PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
        _CRT_SECURE_NO_WARNINGS
    )
    if(MSVC)
        target_compile_options(soundcloud-rpc PRIVATE /utf-8 /EHsc /W3)
        set_property(TARGET soundcloud-rpc PROPERTY
            MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    endif()
    target_link_libraries(soundcloud-rpc PRIVATE
        windowsapp
        winhttp
        normaliz
        ole32
        user32
        shell32
    )
elseif(UNIX)
    find_package(CURL REQUIRED)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET dbus-1)

    add_executable(soundcloud-rpc
        ${COMMON_SOURCES}
        src/http_linux.cpp
        src/media_linux.cpp
        src/discord_ipc_linux.cpp
    )
    target_include_directories(soundcloud-rpc PRIVATE src third_party)
    target_compile_options(soundcloud-rpc PRIVATE -Wall -Wextra -Wno-unused-parameter)
    target_link_libraries(soundcloud-rpc PRIVATE
        CURL::libcurl
        PkgConfig::DBUS
        pthread
    )
else()
    message(FATAL_ERROR "Unsupported platform (Windows and Linux only)")
endif()
