cmake_minimum_required(VERSION 3.24)
project(Limitless LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

set(LIMITLESS_COMMON_DEFS
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
    _WINSOCK_DEPRECATED_NO_WARNINGS
)

add_executable(limitless_pattern_host
    src/tools/pattern_host.cpp
)
target_include_directories(limitless_pattern_host PRIVATE
    third_party/nv-codec-headers/include
    src
)
target_compile_definitions(limitless_pattern_host PRIVATE ${LIMITLESS_COMMON_DEFS})
target_link_libraries(limitless_pattern_host PRIVATE ws2_32 winmm)

add_executable(Limitless WIN32
    src/app/limitless.cpp
    src/app/nv12conv.cpp
    limitless.rc
)
set_source_files_properties(src/app/nv12conv.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
target_include_directories(Limitless PRIVATE
    third_party/nv-codec-headers/include
    src
)
target_compile_definitions(Limitless PRIVATE ${LIMITLESS_COMMON_DEFS})
target_link_libraries(Limitless PRIVATE
    ws2_32 winmm d3d11 dxgi d2d1 dwrite dwmapi windowscodecs ole32 shell32 powrprof iphlpapi advapi32 gdi32 user32 uuid
)

add_custom_command(TARGET Limitless POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
        "$<TARGET_FILE_DIR:Limitless>/fonts"
)
