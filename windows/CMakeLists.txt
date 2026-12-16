cmake_minimum_required(VERSION 3.24)
project(Limitless LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# Static MSVC runtime so the packaged exe is self-contained (no VC++ redistributable needed).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

option(LIMITLESS_EMBED_RUNTIME "Embed fonts, adb, APK and camera helpers into Limitless.exe (single-file package)" OFF)
set(LIMITLESS_RUNTIME_DIR "" CACHE PATH "Staging directory containing the embedded runtime payload")
if(LIMITLESS_EMBED_RUNTIME)
    if(NOT EXISTS "${LIMITLESS_RUNTIME_DIR}/adb.exe")
        message(FATAL_ERROR "LIMITLESS_EMBED_RUNTIME=ON requires staged payload in LIMITLESS_RUNTIME_DIR (run windows/package.ps1)")
    endif()
    string(TIMESTAMP _limitless_stamp "%Y%m%d%H%M%S" UTC)
    set(_stamp_file "${CMAKE_CURRENT_BINARY_DIR}/runtime_stamp.txt")
    file(WRITE "${_stamp_file}" "limitless-runtime-${_limitless_stamp}-${LIMITLESS_RUNTIME_DIR}\n")
    set(_rt_rc "${CMAKE_CURRENT_BINARY_DIR}/runtime_payload.rc")
    file(TO_CMAKE_PATH "${LIMITLESS_RUNTIME_DIR}" _rt_dir)
    file(TO_CMAKE_PATH "${_stamp_file}" _stamp_cm)
    file(WRITE "${_rt_rc}"
        "199 RCDATA \"${_stamp_cm}\"\r\n"
        "201 RCDATA \"${_rt_dir}/fonts/Geist-Regular.ttf\"\r\n"
        "202 RCDATA \"${_rt_dir}/fonts/Geist-Medium.ttf\"\r\n"
        "203 RCDATA \"${_rt_dir}/fonts/Geist-SemiBold.ttf\"\r\n"
        "205 RCDATA \"${_rt_dir}/fonts/GeistMono-Regular.ttf\"\r\n"
        "206 RCDATA \"${_rt_dir}/fonts/GeistMono-Medium.ttf\"\r\n"
        "207 RCDATA \"${_rt_dir}/adb.exe\"\r\n"
        "208 RCDATA \"${_rt_dir}/AdbWinApi.dll\"\r\n"
        "209 RCDATA \"${_rt_dir}/AdbWinUsbApi.dll\"\r\n"
        "210 RCDATA \"${_rt_dir}/limitless.apk\"\r\n"
        "211 RCDATA \"${_rt_dir}/limitless_camtool.exe\"\r\n"
        "212 RCDATA \"${_rt_dir}/limitless_vcam_source.dll\"\r\n"
        "213 RCDATA \"${_rt_dir}/adb-NOTICE.txt\"\r\n"
    )
    message(STATUS "Limitless runtime payload will be embedded from ${_rt_dir}")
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
if(LIMITLESS_EMBED_RUNTIME)
    target_sources(Limitless PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/runtime_payload.rc")
endif()
set_source_files_properties(src/app/nv12conv.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
target_include_directories(Limitless PRIVATE
    third_party/nv-codec-headers/include
    src
)
# C++/WinRT projection headers for Windows.Media.Control (SMTC media session metadata).
file(GLOB _limitless_cppwinrt_dirs LIST_DIRECTORIES true "C:/Program Files (x86)/Windows Kits/10/Include/10.*/cppwinrt")
if(_limitless_cppwinrt_dirs)
    list(SORT _limitless_cppwinrt_dirs)
    list(GET _limitless_cppwinrt_dirs -1 _limitless_cppwinrt_dir)
    target_include_directories(Limitless PRIVATE "${_limitless_cppwinrt_dir}")
endif()
target_compile_definitions(Limitless PRIVATE ${LIMITLESS_COMMON_DEFS})
target_link_libraries(Limitless PRIVATE
    ws2_32 winmm d3d11 dxgi d2d1 dwrite dwmapi windowscodecs ole32 oleaut32 shell32 powrprof iphlpapi advapi32 gdi32 user32 uuid
    mfplat mfuuid mfsensorgroup
)

add_library(limitless_vcam_source SHARED
    src/vcam/vcam_source.cpp
    src/vcam/vcam_source.def
)
target_include_directories(limitless_vcam_source PRIVATE src/vcam)
target_compile_definitions(limitless_vcam_source PRIVATE ${LIMITLESS_COMMON_DEFS})
target_link_libraries(limitless_vcam_source PRIVATE mfplat mfuuid mfsensorgroup ole32 advapi32 user32)
set_target_properties(limitless_vcam_source PROPERTIES OUTPUT_NAME "limitless_vcam_source")

add_executable(limitless_camtool WIN32
    src/tools/camtool.cpp
)
target_compile_definitions(limitless_camtool PRIVATE ${LIMITLESS_COMMON_DEFS})
target_link_libraries(limitless_camtool PRIVATE setupapi cfgmgr32 shell32 advapi32)

add_custom_command(TARGET Limitless POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
        "$<TARGET_FILE_DIR:Limitless>/fonts"
)
