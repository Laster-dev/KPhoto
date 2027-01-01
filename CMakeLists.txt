cmake_minimum_required(VERSION 3.20)
if (NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "Minimum policy version for bundled third-party CMakeLists")
endif()
set(CMAKE_COMPILE_WARNING_AS_ERROR OFF CACHE BOOL "Do not treat third-party compiler warnings as errors" FORCE)
project(KPhoto VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(KPHOTO_PURE_GDI "Build KerneTile UI with pure GDI + CPU rasterizer (zero D3D12)" ON)
option(KPHOTO_ENABLE_WEBP "Build with bundled cross-platform libwebp (static & animated WebP)" ON)
option(KPHOTO_ENABLE_LIBJPEG_TURBO "Build with bundled libjpeg-turbo (SIMD-accelerated JPEG decoding)" ON)
option(KPHOTO_ENABLE_TIFF "Build with bundled libtiff (LZW/Deflate/JPEG & multi-page TIFF)" ON)
option(KPHOTO_ENABLE_SKCMS "Build with bundled skcms (ICC color profile management)" ON)
option(KPHOTO_ENABLE_HEIF_AVIF "Build with bundled libheif + libde265 + libaom (HEIC/HEIF & AVIF decoding)" ON)
option(KPHOTO_BUILD_TESTS "Build KPhoto codec unit tests" OFF)

list(PREPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

if (MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_compile_definitions(
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        UNICODE
        _UNICODE
    )
    if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        string(REPLACE "/O2" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
        string(REPLACE "/Ob2" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
        add_compile_options(
            $<$<COMPILE_LANGUAGE:CXX>:/W3>
            /utf-8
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

include(FetchContent)

function(kphoto_configure_third_party_target tgt)
    if (TARGET ${tgt})
        get_target_property(_tgt_type ${tgt} TYPE)
        if (_tgt_type STREQUAL "INTERFACE_LIBRARY")
            return()
        endif()
        if (MSVC)
            set_target_properties(${tgt} PROPERTIES COMPILE_WARNING_AS_ERROR OFF)
            target_compile_options(${tgt} PRIVATE /W0)
            if (NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
                target_compile_options(${tgt} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/permissive>)
                set_target_properties(${tgt} PROPERTIES STATIC_LIBRARY_OPTIONS "$<$<CONFIG:Release>:/LTCG>")
            endif()
        else()
            target_compile_options(${tgt} PRIVATE -w)
        endif()
    endif()
endfunction()

# ==================== Bundled Cross-Platform libwebp ====================
if (KPHOTO_ENABLE_WEBP)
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
        kphoto_configure_third_party_target(${_webp_tgt})
    endforeach()
endif()

# ==================== Bundled zlib (for libtiff Deflate & PNG iCCP) ====================
set(KPHOTO_NEED_ZLIB OFF)
if (KPHOTO_ENABLE_TIFF OR KPHOTO_ENABLE_SKCMS)
    set(KPHOTO_NEED_ZLIB ON)
endif()

if (KPHOTO_NEED_ZLIB)
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        zlib
        URL https://github.com/madler/zlib/archive/refs/tags/v1.3.1.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(zlib)
    kphoto_configure_third_party_target(zlibstatic)
endif()

# ==================== Bundled libjpeg-turbo (SIMD JPEG) ====================
if (KPHOTO_ENABLE_LIBJPEG_TURBO)
    find_program(_KPHOTO_NASM NAMES nasm yasm)
    if (_KPHOTO_NASM)
        set(_KPHOTO_JPEG_SIMD ON)
        message(STATUS "KPhoto: Found assembler ${_KPHOTO_NASM}; enabling libjpeg-turbo SIMD")
    else()
        set(_KPHOTO_JPEG_SIMD OFF)
        message(STATUS "KPhoto: NASM/YASM not found; building libjpeg-turbo without x86 ASM SIMD")
    endif()

    FetchContent_Declare(
        libjpeg_turbo
        URL https://github.com/libjpeg-turbo/libjpeg-turbo/archive/refs/tags/3.1.0.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_GetProperties(libjpeg_turbo)
    if (NOT libjpeg_turbo_POPULATED)
        FetchContent_Populate(libjpeg_turbo)
    endif()

    set(_KPHOTO_JPEG_BUILD "${CMAKE_BINARY_DIR}/_deps/libjpeg_turbo-build")
    set(_KPHOTO_JPEG_INSTALL "${CMAKE_BINARY_DIR}/_deps/libjpeg_turbo-install")
    if (MSVC)
        set(_KPHOTO_JPEG_LIB "${_KPHOTO_JPEG_INSTALL}/lib/jpeg-static.lib")
    else()
        set(_KPHOTO_JPEG_LIB "${_KPHOTO_JPEG_INSTALL}/lib/libjpeg.a")
    endif()

    if (NOT EXISTS "${_KPHOTO_JPEG_LIB}")
        set(_KPHOTO_JPEG_BUILD_TYPE "${CMAKE_BUILD_TYPE}")
        if (NOT _KPHOTO_JPEG_BUILD_TYPE)
            set(_KPHOTO_JPEG_BUILD_TYPE "Release")
        endif()
        set(_KPHOTO_JPEG_ARGS
            -G "${CMAKE_GENERATOR}"
            -S "${libjpeg_turbo_SOURCE_DIR}"
            -B "${_KPHOTO_JPEG_BUILD}"
            -DCMAKE_BUILD_TYPE=${_KPHOTO_JPEG_BUILD_TYPE}
            -DCMAKE_INSTALL_PREFIX=${_KPHOTO_JPEG_INSTALL}
            -DCMAKE_INSTALL_LIBDIR=lib
            -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}
            -DENABLE_SHARED=OFF
            -DENABLE_STATIC=ON
            -DWITH_TURBOJPEG=OFF
            -DWITH_TOOLS=OFF
            -DWITH_JAVA=OFF
            -DWITH_CRT_DLL=OFF
            -DWITH_SIMD=${_KPHOTO_JPEG_SIMD}
        )
        if (CMAKE_GENERATOR_PLATFORM)
            list(APPEND _KPHOTO_JPEG_ARGS -A "${CMAKE_GENERATOR_PLATFORM}")
        endif()
        if (CMAKE_GENERATOR_TOOLSET)
            list(APPEND _KPHOTO_JPEG_ARGS -T "${CMAKE_GENERATOR_TOOLSET}")
        endif()
        message(STATUS "KPhoto: Configuring and building bundled libjpeg-turbo 3.1.0...")
        execute_process(COMMAND "${CMAKE_COMMAND}" ${_KPHOTO_JPEG_ARGS} RESULT_VARIABLE _jpeg_cfg_rc)
        if (NOT _jpeg_cfg_rc EQUAL 0)
            message(FATAL_ERROR "Failed to configure bundled libjpeg-turbo (exit ${_jpeg_cfg_rc})")
        endif()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" --build "${_KPHOTO_JPEG_BUILD}" --config ${_KPHOTO_JPEG_BUILD_TYPE} --parallel
            RESULT_VARIABLE _jpeg_bld_rc
        )
        if (NOT _jpeg_bld_rc EQUAL 0)
            message(FATAL_ERROR "Failed to build bundled libjpeg-turbo (exit ${_jpeg_bld_rc})")
        endif()
        execute_process(
            COMMAND "${CMAKE_COMMAND}" --install "${_KPHOTO_JPEG_BUILD}" --config ${_KPHOTO_JPEG_BUILD_TYPE}
            RESULT_VARIABLE _jpeg_inst_rc
        )
        if (NOT _jpeg_inst_rc EQUAL 0)
            message(FATAL_ERROR "Failed to install bundled libjpeg-turbo (exit ${_jpeg_inst_rc})")
        endif()
    endif()

    set(KPHOTO_JPEG_INCLUDE_DIR "${_KPHOTO_JPEG_INSTALL}/include")
    add_library(jpeg-static STATIC IMPORTED GLOBAL)
    set_target_properties(jpeg-static PROPERTIES
        IMPORTED_LOCATION "${_KPHOTO_JPEG_LIB}"
        INTERFACE_INCLUDE_DIRECTORIES "${KPHOTO_JPEG_INCLUDE_DIR}"
    )
endif()

# ==================== Bundled libtiff (LZW / Deflate / JPEG / Multi-Page) ====================
if (KPHOTO_ENABLE_TIFF)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(tiff-tools OFF CACHE BOOL "" FORCE)
    set(tiff-tests OFF CACHE BOOL "" FORCE)
    set(tiff-contrib OFF CACHE BOOL "" FORCE)
    set(tiff-docs OFF CACHE BOOL "" FORCE)
    set(tiff-install OFF CACHE BOOL "" FORCE)
    set(cxx OFF CACHE BOOL "" FORCE)
    set(lzma OFF CACHE BOOL "" FORCE)
    set(zstd OFF CACHE BOOL "" FORCE)
    set(webp OFF CACHE BOOL "" FORCE)
    set(lerc OFF CACHE BOOL "" FORCE)
    set(jbig OFF CACHE BOOL "" FORCE)
    set(jpeg12 OFF CACHE BOOL "" FORCE)
    set(libdeflate OFF CACHE BOOL "" FORCE)
    set(zlib ON CACHE BOOL "" FORCE)
    if (KPHOTO_ENABLE_LIBJPEG_TURBO)
        set(jpeg ON CACHE BOOL "" FORCE)
    else()
        set(jpeg OFF CACHE BOOL "" FORCE)
    endif()

    FetchContent_Declare(
        libtiff
        URL https://github.com/libsdl-org/libtiff/archive/refs/tags/v4.7.0.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(libtiff)
    foreach(_tiff_tgt IN ITEMS tiff tiff_port)
        kphoto_configure_third_party_target(${_tiff_tgt})
    endforeach()
endif()

# ==================== Bundled skcms (Lightweight ICC Color Management) ====================
if (KPHOTO_ENABLE_SKCMS)
    FetchContent_Declare(
        skcms
        URL https://skia.googlesource.com/skcms/+archive/refs/heads/main.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(skcms)
    add_library(skcms STATIC
        "${skcms_SOURCE_DIR}/skcms.cc"
        "${skcms_SOURCE_DIR}/src/skcms_TransformBaseline.cc"
    )
    target_include_directories(skcms PUBLIC "${skcms_SOURCE_DIR}")
    target_compile_definitions(skcms PRIVATE SKCMS_DISABLE_HSW SKCMS_DISABLE_SKX)
    kphoto_configure_third_party_target(skcms)
endif()

# ==================== Bundled libheif + libde265 + libaom (HEIC/HEIF & AVIF) ====================
if (KPHOTO_ENABLE_HEIF_AVIF)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

    # 1. libde265 (HEVC / H.265 decoder for HEIC/HEIF)
    set(ENABLE_SDL OFF CACHE BOOL "" FORCE)
    set(ENABLE_DECODER OFF CACHE BOOL "" FORCE)
    set(ENABLE_ENCODER OFF CACHE BOOL "" FORCE)
    set(DISABLE_SSE OFF CACHE BOOL "" FORCE)
    set(BUILD_FRAMEWORK OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        libde265
        URL https://github.com/strukturag/libde265/archive/refs/tags/v1.0.15.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(libde265)
    if (TARGET de265)
        target_compile_definitions(de265 PUBLIC LIBDE265_STATIC_BUILD)
    endif()
    foreach(_de265_tgt IN ITEMS de265 dec265 x86 x86_sse arm encoder algo)
        kphoto_configure_third_party_target(${_de265_tgt})
    endforeach()

    # 2. libaom (AV1 decoder-only for AVIF)
    if (WIN32 AND NOT PERL_EXECUTABLE)
        find_package(Git QUIET)
        set(_KPHOTO_PERL_HINTS)
        if (GIT_EXECUTABLE)
            get_filename_component(_KPHOTO_GIT_DIR "${GIT_EXECUTABLE}" DIRECTORY)
            get_filename_component(_KPHOTO_GIT_ROOT "${_KPHOTO_GIT_DIR}" DIRECTORY)
            list(APPEND _KPHOTO_PERL_HINTS "${_KPHOTO_GIT_ROOT}/usr/bin")
        endif()
        list(APPEND _KPHOTO_PERL_HINTS "C:/Program Files/Git/usr/bin" "C:/Program Files (x86)/Git/usr/bin")
        find_program(PERL_EXECUTABLE NAMES perl HINTS ${_KPHOTO_PERL_HINTS})
    endif()
    set(CONFIG_AV1_DECODER 1 CACHE STRING "" FORCE)
    set(CONFIG_AV1_ENCODER 0 CACHE STRING "" FORCE)
    set(ENABLE_DOCS 0 CACHE STRING "" FORCE)
    set(ENABLE_EXAMPLES 0 CACHE STRING "" FORCE)
    set(ENABLE_TESTS 0 CACHE STRING "" FORCE)
    set(ENABLE_TESTDATA 0 CACHE STRING "" FORCE)
    set(ENABLE_TOOLS 0 CACHE STRING "" FORCE)
    set(ENABLE_WERROR 0 CACHE STRING "" FORCE)
    set(AOM_TARGET_CPU generic CACHE STRING "" FORCE)
    find_program(_KPHOTO_AOM_NASM NAMES nasm yasm)
    if (_KPHOTO_AOM_NASM AND CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64")
        set(AOM_TARGET_CPU x86_64 CACHE STRING "" FORCE)
    endif()
    set(_KPHOTO_SAVED_C_FLAGS "${CMAKE_C_FLAGS}")
    set(_KPHOTO_SAVED_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
    set(_KPHOTO_SAVED_C_FLAGS_REL "${CMAKE_C_FLAGS_RELEASE}")
    set(_KPHOTO_SAVED_CXX_FLAGS_REL "${CMAKE_CXX_FLAGS_RELEASE}")
    set(_KPHOTO_SAVED_C_FLAGS_DBG "${CMAKE_C_FLAGS_DEBUG}")
    set(_KPHOTO_SAVED_CXX_FLAGS_DBG "${CMAKE_CXX_FLAGS_DEBUG}")
    FetchContent_Declare(
        aom
        URL https://aomedia.googlesource.com/aom/+archive/refs/tags/v3.11.0.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(aom)
    set(CMAKE_C_FLAGS "${_KPHOTO_SAVED_C_FLAGS}" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS "${_KPHOTO_SAVED_CXX_FLAGS}" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_RELEASE "${_KPHOTO_SAVED_C_FLAGS_REL}" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_RELEASE "${_KPHOTO_SAVED_CXX_FLAGS_REL}" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS_DEBUG "${_KPHOTO_SAVED_C_FLAGS_DBG}" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS_DEBUG "${_KPHOTO_SAVED_CXX_FLAGS_DBG}" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS "${_KPHOTO_SAVED_C_FLAGS}")
    set(CMAKE_CXX_FLAGS "${_KPHOTO_SAVED_CXX_FLAGS}")
    set(CMAKE_C_FLAGS_RELEASE "${_KPHOTO_SAVED_C_FLAGS_REL}")
    set(CMAKE_CXX_FLAGS_RELEASE "${_KPHOTO_SAVED_CXX_FLAGS_REL}")
    set(CMAKE_C_FLAGS_DEBUG "${_KPHOTO_SAVED_C_FLAGS_DBG}")
    set(CMAKE_CXX_FLAGS_DEBUG "${_KPHOTO_SAVED_CXX_FLAGS_DBG}")
    set(AOM_INCLUDE_DIR "${aom_SOURCE_DIR}" CACHE PATH "" FORCE)
    set(AOM_LIBRARY "$<BUILD_INTERFACE:aom>" CACHE STRING "" FORCE)
    foreach(_aom_tgt IN ITEMS aom aom_av1_common aom_av1_decoder aom_dsp aom_dsp_common aom_dsp_decoder aom_mem aom_ports aom_util)
        kphoto_configure_third_party_target(${_aom_tgt})
    endforeach()

    # 3. libheif (unified HEIC/HEIF + AVIF container & decoder)
    set(ENABLE_PLUGIN_LOADING OFF CACHE BOOL "" FORCE)
    set(WITH_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(WITH_GDK_PIXBUF OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(WITH_LIBDE265 ON CACHE BOOL "" FORCE)
    set(WITH_AOM_DECODER ON CACHE BOOL "" FORCE)
    set(WITH_AOM_ENCODER OFF CACHE BOOL "" FORCE)
    set(WITH_X265 OFF CACHE BOOL "" FORCE)
    set(WITH_DAV1D OFF CACHE BOOL "" FORCE)
    set(WITH_RAV1E OFF CACHE BOOL "" FORCE)
    set(WITH_SvtEnc OFF CACHE BOOL "" FORCE)
    set(WITH_JPEG_DECODER OFF CACHE BOOL "" FORCE)
    set(WITH_JPEG_ENCODER OFF CACHE BOOL "" FORCE)
    set(WITH_OpenJPEG_DECODER OFF CACHE BOOL "" FORCE)
    set(WITH_OpenJPEG_ENCODER OFF CACHE BOOL "" FORCE)
    set(WITH_LIBSHARPYUV OFF CACHE BOOL "" FORCE)
    set(WITH_UNCOMPRESSED_CODEC OFF CACHE BOOL "" FORCE)
    set(WITH_FFMPEG_DECODER OFF CACHE BOOL "" FORCE)
    set(WITH_KVAZAAR OFF CACHE BOOL "" FORCE)
    set(WITH_UVG266 OFF CACHE BOOL "" FORCE)
    set(WITH_VVDEC OFF CACHE BOOL "" FORCE)
    set(WITH_VVENC OFF CACHE BOOL "" FORCE)
    set(WITH_OPENH264_DECODER OFF CACHE BOOL "" FORCE)
    set(WITH_X264 OFF CACHE BOOL "" FORCE)
    set(WITH_HEADER_COMPRESSION OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        libheif
        URL https://github.com/strukturag/libheif/archive/refs/tags/v1.19.5.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(libheif)
    set(CMAKE_C_FLAGS "${_KPHOTO_SAVED_C_FLAGS}" CACHE STRING "" FORCE)
    set(CMAKE_CXX_FLAGS "${_KPHOTO_SAVED_CXX_FLAGS}" CACHE STRING "" FORCE)
    set(CMAKE_C_FLAGS "${_KPHOTO_SAVED_C_FLAGS}")
    set(CMAKE_CXX_FLAGS "${_KPHOTO_SAVED_CXX_FLAGS}")
    kphoto_configure_third_party_target(heif)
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
elseif (UNIX AND NOT APPLE)
    target_compile_options(kernetile_sdk PRIVATE -w)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(KPHOTO_PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)
    target_link_libraries(kernetile_sdk PUBLIC PkgConfig::KPHOTO_PANGOCAIRO X11 pthread dl m)
endif()

# ==================== KPhoto Codec Library ====================
add_library(kphoto_codecs STATIC
    src/codec/exif_parser.cpp
    src/codec/icc_profile.cpp
    src/codec/apng_codec.cpp
    src/codec/jpeg_turbo_codec.cpp
    src/codec/tiff_codec.cpp
    src/codec/heif_avif_codec.cpp
    src/codec/classic_codecs.cpp
    src/codec/codec_registry.cpp
)
target_include_directories(kphoto_codecs PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(kphoto_codecs PUBLIC kernetile_sdk)
target_compile_definitions(kphoto_codecs PUBLIC
    $<$<BOOL:${KPHOTO_ENABLE_WEBP}>:KPHOTO_HAS_WEBP=1>
    $<$<BOOL:${KPHOTO_NEED_ZLIB}>:KPHOTO_HAS_ZLIB=1>
    $<$<BOOL:${KPHOTO_ENABLE_LIBJPEG_TURBO}>:KPHOTO_HAS_LIBJPEG_TURBO=1>
    $<$<BOOL:${KPHOTO_ENABLE_TIFF}>:KPHOTO_HAS_TIFF=1>
    $<$<BOOL:${KPHOTO_ENABLE_SKCMS}>:KPHOTO_HAS_SKCMS=1>
    $<$<BOOL:${KPHOTO_ENABLE_HEIF_AVIF}>:KPHOTO_HAS_HEIF_AVIF=1>
)
if (KPHOTO_ENABLE_WEBP)
    target_link_libraries(kphoto_codecs PRIVATE webp webpdemux)
    target_include_directories(kphoto_codecs PRIVATE "${libwebp_SOURCE_DIR}/src")
endif()
if (KPHOTO_NEED_ZLIB)
    target_link_libraries(kphoto_codecs PRIVATE zlibstatic)
    target_include_directories(kphoto_codecs PRIVATE "${zlib_SOURCE_DIR}" "${zlib_BINARY_DIR}")
endif()
if (KPHOTO_ENABLE_LIBJPEG_TURBO)
    target_link_libraries(kphoto_codecs PRIVATE jpeg-static)
    target_include_directories(kphoto_codecs PRIVATE "${KPHOTO_JPEG_INCLUDE_DIR}")
endif()
if (KPHOTO_ENABLE_TIFF)
    target_link_libraries(kphoto_codecs PRIVATE tiff)
    target_include_directories(kphoto_codecs PRIVATE "${libtiff_SOURCE_DIR}/libtiff" "${libtiff_BINARY_DIR}/libtiff")
endif()
if (KPHOTO_ENABLE_SKCMS)
    target_link_libraries(kphoto_codecs PRIVATE skcms)
endif()
if (KPHOTO_ENABLE_HEIF_AVIF)
    target_link_libraries(kphoto_codecs PRIVATE heif)
    target_include_directories(kphoto_codecs PRIVATE
        "${libheif_SOURCE_DIR}/libheif/api"
        "${libheif_BINARY_DIR}"
    )
endif()
if (MSVC)
    target_compile_options(kphoto_codecs PRIVATE /bigobj)
endif()

# ==================== KPhoto Executable ====================
set(KPHOTO_SOURCES
    src/main.cpp
    src/app/settings_state.cpp
    src/app/settings_page.cpp
    src/viewer/photo_canvas.cpp
    src/viewer/photo_chrome.cpp
)
if (WIN32)
    list(APPEND KPHOTO_SOURCES resources/kphoto.rc)
endif()

add_executable(KPhoto WIN32 ${KPHOTO_SOURCES})
target_compile_definitions(KPhoto PRIVATE
    KPHOTO_APP_VERSION="${PROJECT_VERSION}"
)
target_link_libraries(KPhoto PRIVATE kphoto_codecs)

if (MSVC)
    target_compile_options(KPhoto PRIVATE /bigobj)
    target_link_options(KPhoto PRIVATE
        "/SUBSYSTEM:WINDOWS"
        "/ENTRY:mainCRTStartup"
        $<$<CONFIG:Release>:/NODEFAULTLIB:libucrt.lib>
        $<$<CONFIG:Release>:ucrt.lib>
    )
elseif (UNIX AND NOT APPLE)
    target_link_libraries(KPhoto PRIVATE X11 pthread dl m)
endif()

# ==================== Optional Codec Unit Tests ====================
if (KPHOTO_BUILD_TESTS)
    enable_testing()
    add_executable(kphoto_codec_tests tests/codec_tests.cpp)
    target_link_libraries(kphoto_codec_tests PRIVATE kphoto_codecs)
    if (KPHOTO_ENABLE_TIFF)
        target_link_libraries(kphoto_codec_tests PRIVATE tiff)
        target_include_directories(kphoto_codec_tests PRIVATE "${libtiff_SOURCE_DIR}/libtiff" "${libtiff_BINARY_DIR}/libtiff")
    endif()
    if (KPHOTO_ENABLE_LIBJPEG_TURBO)
        target_link_libraries(kphoto_codec_tests PRIVATE jpeg-static)
        target_include_directories(kphoto_codec_tests PRIVATE "${KPHOTO_JPEG_INCLUDE_DIR}")
    endif()
    if (KPHOTO_NEED_ZLIB)
        target_link_libraries(kphoto_codec_tests PRIVATE zlibstatic)
        target_include_directories(kphoto_codec_tests PRIVATE "${zlib_SOURCE_DIR}" "${zlib_BINARY_DIR}")
    endif()
    if (KPHOTO_ENABLE_SKCMS)
        target_link_libraries(kphoto_codec_tests PRIVATE skcms)
    endif()
    if (KPHOTO_ENABLE_HEIF_AVIF)
        target_link_libraries(kphoto_codec_tests PRIVATE heif)
        target_include_directories(kphoto_codec_tests PRIVATE
            "${libheif_SOURCE_DIR}/libheif/api"
            "${libheif_BINARY_DIR}"
        )
    endif()
    if (UNIX AND NOT APPLE)
        target_link_libraries(kphoto_codec_tests PRIVATE X11 pthread dl m)
    endif()
    add_test(NAME kphoto_codec_tests COMMAND kphoto_codec_tests)
endif()

