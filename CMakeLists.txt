cmake_minimum_required(VERSION 3.20)
project(KPhoto VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(KPHOTO_PURE_GDI "Build KerneTile UI with pure GDI + CPU rasterizer (zero D3D12)" OFF)

if (MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    string(REPLACE "/GR" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    add_compile_definitions(
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
        _HAS_EXCEPTIONS=0
        _HAS_STATIC_RTTI=0
    )
    if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        string(REPLACE "/O2" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
        string(REPLACE "/Ob2" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
        add_compile_options(
            /W3
            /utf-8
            /EHs-c-
            /GR-
            -Wno-missing-field-initializers
            -Wno-unused-parameter
            $<$<CONFIG:Release>:/GS->
            $<$<CONFIG:Release>:/clang:-Oz>
            $<$<CONFIG:Release>:/clang:-ffunction-sections>
            $<$<CONFIG:Release>:/clang:-fdata-sections>
            $<$<CONFIG:Release>:/clang:-fmerge-all-constants>
            $<$<CONFIG:Release>:/clang:-flto>
        )
        add_link_options(
            $<$<CONFIG:Release>:/OPT:REF>
            $<$<CONFIG:Release>:/OPT:ICF>
            $<$<CONFIG:Release>:/DEBUG:NONE>
        )
    else()
        string(REPLACE "/O2" "/O1" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
        string(REPLACE "/Ob2" "/Ob1" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
        add_compile_options(
            /W4
            /permissive-
            /utf-8
            /EHs-c-
            /GR-
            /wd4100
            /wd4201
            $<$<CONFIG:Release>:/O1>
            $<$<CONFIG:Release>:/Os>
            $<$<CONFIG:Release>:/GF>
            $<$<CONFIG:Release>:/Gy>
            $<$<CONFIG:Release>:/Gw>
            $<$<CONFIG:Release>:/GL>
        )
        add_link_options(
            $<$<CONFIG:Release>:/LTCG>
            $<$<CONFIG:Release>:/OPT:REF>
            $<$<CONFIG:Release>:/OPT:ICF=5>
            $<$<CONFIG:Release>:/DEBUG:NONE>
            $<$<CONFIG:Release>:/INCREMENTAL:NO>
        )
    endif()
endif()

add_library(kernetile_sdk STATIC
    third_party/kernetile/kernetile.cpp
)
target_include_directories(kernetile_sdk PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/kernetile
)
if (KPHOTO_PURE_GDI)
    target_compile_definitions(kernetile_sdk PUBLIC KERNETILE_PURE_GDI=1)
endif()
if (MSVC)
    target_compile_options(kernetile_sdk PRIVATE /W0 /bigobj)
    if (NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        set_target_properties(kernetile_sdk PROPERTIES STATIC_LIBRARY_OPTIONS "$<$<CONFIG:Release>:/LTCG>")
    endif()
endif()

add_executable(KPhoto WIN32
    src/main.cpp
    resources/kphoto.rc
)
target_compile_definitions(KPhoto PRIVATE
    KPHOTO_APP_VERSION="${PROJECT_VERSION}"
)
target_link_libraries(KPhoto PRIVATE kernetile_sdk)

if (MSVC)
    target_compile_options(KPhoto PRIVATE /bigobj)
    target_link_options(KPhoto PRIVATE
        "/SUBSYSTEM:WINDOWS"
        "/ENTRY:mainCRTStartup"
        $<$<CONFIG:Release>:/NODEFAULTLIB:libucrt.lib>
        $<$<CONFIG:Release>:ucrt.lib>
    )
endif()
