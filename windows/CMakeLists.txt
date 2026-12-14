cmake_minimum_required(VERSION 3.24)
project(Limitless LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

add_executable(limitless_pattern_host
    src/tools/pattern_host.cpp
)
target_include_directories(limitless_pattern_host PRIVATE
    third_party/nv-codec-headers/include
    src
)
target_compile_definitions(limitless_pattern_host PRIVATE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
    _WINSOCK_DEPRECATED_NO_WARNINGS
)
target_link_libraries(limitless_pattern_host PRIVATE ws2_32 winmm)
