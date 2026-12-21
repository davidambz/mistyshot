cmake_minimum_required(VERSION 3.20)
project(mistyshot CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Release builds get it from the git tag (see .github/workflows/release.yml).
set(MISTY_VERSION "1.0.0" CACHE STRING "MistyShot version (X.Y.Z)")
if(NOT MISTY_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
  message(FATAL_ERROR "MISTY_VERSION must be X.Y.Z, got '${MISTY_VERSION}'")
endif()
set(MISTY_VERSION_MAJOR ${CMAKE_MATCH_1})
set(MISTY_VERSION_MINOR ${CMAKE_MATCH_2})
set(MISTY_VERSION_PATCH ${CMAKE_MATCH_3})

find_package(Threads REQUIRED)

add_library(misty_core STATIC src/core/tonemap.cpp)
target_link_libraries(misty_core PUBLIC Threads::Threads)

enable_testing()
add_executable(tonemap_test tests/tonemap_test.cpp)
target_link_libraries(tonemap_test PRIVATE misty_core)
add_test(NAME tonemap COMMAND tonemap_test)

if(WIN32)
  enable_language(RC)
  add_executable(mistyshot WIN32
    src/win/main.cpp
    src/win/capture.cpp
    src/win/overlay.cpp
    src/win/save.cpp
    src/win/elevation.cpp
    res/app.rc)
  target_compile_definitions(mistyshot PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN
    MISTY_VERSION_STR="${MISTY_VERSION}"
    MISTY_VERSION_MAJOR=${MISTY_VERSION_MAJOR}
    MISTY_VERSION_MINOR=${MISTY_VERSION_MINOR}
    MISTY_VERSION_PATCH=${MISTY_VERSION_PATCH})
  target_compile_options(mistyshot PRIVATE /utf-8 /EHsc /permissive- /W3 /bigobj)
  target_link_options(mistyshot PRIVATE /MANIFEST:NO)
  target_link_libraries(mistyshot PRIVATE misty_core
    d3d11 dxgi dwmapi windowscodecs windowsapp shlwapi shell32 ole32 oleaut32 user32 gdi32 advapi32 secur32)
endif()

if(WIN32)
  # Test tool: HDR pattern window + capture checker.
  add_executable(hdrpattern tools/hdrpattern.cpp src/win/capture.cpp)
  target_compile_definitions(hdrpattern PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_compile_options(hdrpattern PRIVATE /utf-8 /EHsc /permissive- /W3)
  target_link_libraries(hdrpattern PRIVATE misty_core d3d11 dxgi windowscodecs windowsapp ole32 user32)
endif()
