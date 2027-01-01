cmake_minimum_required(VERSION 3.20)
project(KPhoto VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(KPHOTO_PURE_GDI "Build KerneTile UI with pure GDI + CPU rasterizer (zero D3D12)" OFF)
option(KPHOTO_ENABLE_WEBP "Build with bundled cross-platform libwebp (static & animated WebP)" ON)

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
            $<$<COMPILE_LANGUAGE:CXX>:/W3>
            /utf-8
            $<$<COMPILE_LANGUAGE:CXX>:/EHs-c->
            $<$<COMPILE_LANGUAGE:CXX>:/GR->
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
        string(REPLACE "/O2" "/O1" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
        string(REPLACE "/Ob2" "/Ob1" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
        add_compile_options(
            $<$<COMPILE_LANGUAGE:CXX>:/W4>
            $<$<COMPILE_LANGUAGE:CXX>:/permissive->
            /utf-8
            $<$<COMPILE_LANGUAGE:CXX>:/EHs-c->
            $<$<COMPILE_LANGUAGE:CXX>:/GR->
            $<$<COMPILE_LANGUAGE:CXX>:/wd4100>
            $<$<COMPILE_LANGUAGE:CXX>:/wd4201>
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

# ==================== Bundled Cross-Platform libwebp ====================
if (KPHOTO_ENABLE_WEBP)
    include(FetchContent)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_ANIM_UTILS OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_CWEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_DWEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_GIF2WEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_IMG2WEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_VWEBP OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_WEBPINFO OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_LIBWEBPMUX OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_WEBPMUX OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_EXTRAS OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_WEBP_JS OFF CACHE BOOL "" FORCE)
    set(WEBP_BUILD_FUZZTEST OFF CACHE BOOL "" FORCE)
    set(WEBP_LINK_STATIC ON CACHE BOOL "" FORCE)

    FetchContent_Declare(
        libwebp
        URL https://github.com/webmproject/libwebp/archive/refs/tags/v1.5.0.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(libwebp)
    foreach(_webp_tgt IN ITEMS webp webpdecoder webpdemux sharpyuv)
        if (TARGET ${_webp_tgt} AND MSVC)
            target_compile_options(${_webp_tgt} PRIVATE /W0)
            if (NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
                set_target_properties(${_webp_tgt} PROPERTIES STATIC_LIBRARY_OPTIONS "$<$<CONFIG:Release>:/LTCG>")
            endif()
        endif()
    endforeach()
endif()

# ==================== KerneTile SDK ====================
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

# ==================== KPhoto Executable ====================
set(KPHOTO_SOURCES
    src/main.cpp
    src/codec/exif_parser.cpp
    src/codec/codec_registry.cpp
    src/viewer/photo_canvas.cpp
    src/viewer/photo_chrome.cpp
)
if (WIN32)
    list(APPEND KPHOTO_SOURCES resources/kphoto.rc)
endif()

add_executable(KPhoto WIN32 ${KPHOTO_SOURCES})
target_include_directories(KPhoto PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_definitions(KPhoto PRIVATE
    KPHOTO_APP_VERSION="${PROJECT_VERSION}"
    $<$<BOOL:${KPHOTO_ENABLE_WEBP}>:KPHOTO_HAS_WEBP=1>
)
target_link_libraries(KPhoto PRIVATE kernetile_sdk)
if (KPHOTO_ENABLE_WEBP)
    target_link_libraries(KPhoto PRIVATE webp webpdemux)
    target_include_directories(KPhoto PRIVATE "${libwebp_SOURCE_DIR}/src")
endif()

if (MSVC)
    target_compile_options(KPhoto PRIVATE /bigobj)
    target_link_options(KPhoto PRIVATE
        "/SUBSYSTEM:WINDOWS"
        "/ENTRY:mainCRTStartup"
        $<$<CONFIG:Release>:/NODEFAULTLIB:libucrt.lib>
        $<$<CONFIG:Release>:ucrt.lib>
    )
endif()
