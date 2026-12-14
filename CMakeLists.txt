cmake_minimum_required(VERSION 3.20)

# Static vcpkg libs + static CRT => a single self-contained mirv_extended.dll
if(NOT DEFINED VCPKG_TARGET_TRIPLET)
    set(VCPKG_TARGET_TRIPLET "x64-windows-static" CACHE STRING "")
endif()

# Automatically attach Visual Studio 2026's built-in vcpkg before project()
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    set(VS_VCPKG_TOOLCHAIN "C:/Program Files/Microsoft Visual Studio/18/Community/VC/vcpkg/scripts/buildsystems/vcpkg.cmake")
    if(EXISTS "${VS_VCPKG_TOOLCHAIN}")
        set(CMAKE_TOOLCHAIN_FILE "${VS_VCPKG_TOOLCHAIN}" CACHE STRING "")
    endif()
endif()

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(mirv_extended LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(minhook CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(mirv_extended SHARED dllmain.cpp)

target_compile_definitions(mirv_extended PRIVATE UNICODE _UNICODE)
target_compile_options(mirv_extended PRIVATE /EHa /W3 /utf-8)

target_link_libraries(mirv_extended PRIVATE
    minhook::minhook
    nlohmann_json::nlohmann_json
)

set_target_properties(mirv_extended PROPERTIES
    PREFIX ""
    OUTPUT_NAME "mirv_extended"
)
