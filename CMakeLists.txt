cmake_minimum_required(VERSION 3.20)
if (NOT DEFINED CMAKE_POLICY_VERSION_MINIMUM)
    set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "Minimum policy version for bundled third-party CMakeLists")
endif()
set(CMAKE_COMPILE_WARNING_AS_ERROR OFF CACHE BOOL "Do not treat third-party compiler warnings as errors" FORCE)
set(KPHOTO_VERSION "0.0.1" CACHE STRING "KPhoto version")
project(KPhoto VERSION ${KPHOTO_VERSION} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(KPHOTO_PURE_GDI "Build KerneTile UI with pure GDI + CPU rasterizer (zero D3D12)" ON)
option(KPHOTO_ENABLE_WEBP "Build with bundled cross-platform libwebp (static & animated WebP)" ON)
option(KPHOTO_ENABLE_LIBJPEG_TURBO "Build with bundled libjpeg-turbo (SIMD-accelerated JPEG decoding; stb_image handles JPEG when OFF)" OFF)
option(KPHOTO_ENABLE_TIFF "Build with bundled libtiff (LZW/Deflate/JPEG & multi-page TIFF)" ON)
option(KPHOTO_ENABLE_SKCMS "Build with bundled skcms (ICC color profile management)" ON)
option(KPHOTO_ENABLE_HEIF_AVIF "Build with bundled libheif + libde265 + libaom (HEIC/HEIF & AVIF decoding)" ON)
option(KPHOTO_ENABLE_LUNASVG "Build with bundled LunaSVG + PlutoVG (full SVG 1.1/2.0 + <text> + CSS)" ON)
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
        add_compile_definitions(_ALLOW_COMPILER_AND_STL_VERSION_MISMATCH)
        string(REPLACE "/O2" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
        string(REPLACE "/Ob2" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")
        string(REPLACE "/O2" "" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
        string(REPLACE "/Ob2" "" CMAKE_C_FLAGS_RELEASE "${CMAKE_C_FLAGS_RELEASE}")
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
elseif (UNIX AND NOT APPLE)
    if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        add_compile_options(
            $<$<CONFIG:Release>:-Oz>
            $<$<CONFIG:Release>:-ffunction-sections>
            $<$<CONFIG:Release>:-fdata-sections>
            $<$<CONFIG:Release>:-fmerge-all-constants>
            $<$<CONFIG:Release>:-flto=thin>
        )
        add_link_options(
            $<$<CONFIG:Release>:-fuse-ld=lld>
            $<$<CONFIG:Release>:-flto=thin>
            $<$<CONFIG:Release>:-Wl,--gc-sections>
            $<$<CONFIG:Release>:-Wl,--icf=all>
        )
    else()
        add_compile_options(
            $<$<CONFIG:Release>:-Os>
            $<$<CONFIG:Release>:-ffunction-sections>
            $<$<CONFIG:Release>:-fdata-sections>
        )
        add_link_options(
            $<$<CONFIG:Release>:-Wl,--gc-sections>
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
    FetchContent_Populate(libwebp)
    if (MSVC AND CMAKE_C_COMPILER_ID STREQUAL "Clang" AND CMAKE_SYSTEM_PROCESSOR MATCHES "ARM64|aarch64")
        if (EXISTS "${libwebp_SOURCE_DIR}/cmake/cpu.cmake")
            file(READ "${libwebp_SOURCE_DIR}/cmake/cpu.cmake" _webp_cpu)
            string(REPLACE "-mfpu=neon" "-D_KPHOTO_ARM64_NEON=1" _webp_cpu_patched "${_webp_cpu}")
            string(REPLACE ";-mdspr2;;-mmsa" ";-mdspr2;-D_KPHOTO_ARM64_NEON=1;-mmsa" _webp_cpu_patched "${_webp_cpu_patched}")
            if (NOT _webp_cpu STREQUAL _webp_cpu_patched)
                file(WRITE "${libwebp_SOURCE_DIR}/cmake/cpu.cmake" "${_webp_cpu_patched}")
            endif()
        endif()
    endif()
    add_subdirectory("${libwebp_SOURCE_DIR}" "${libwebp_BINARY_DIR}" EXCLUDE_FROM_ALL)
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
    set(ccitt ON CACHE BOOL "" FORCE)
    set(thunder OFF CACHE BOOL "" FORCE)
    set(next OFF CACHE BOOL "" FORCE)
    set(logluv OFF CACHE BOOL "" FORCE)
    set(pixarlog OFF CACHE BOOL "" FORCE)
    set(mdi OFF CACHE BOOL "" FORCE)
    set(old-jpeg OFF CACHE BOOL "" FORCE)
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

# ==================== Bundled LunaSVG (+ built-in PlutoVG: Full SVG 1.1/2.0 + <text> + CSS) ====================
if (KPHOTO_ENABLE_LUNASVG)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(PLUTOVG_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(LUNASVG_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(
        lunasvg
        URL https://github.com/sammycage/lunasvg/archive/refs/tags/v3.5.0.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(lunasvg)
    kphoto_configure_third_party_target(plutovg)
    kphoto_configure_third_party_target(lunasvg)
    if (MSVC)
        target_compile_options(lunasvg PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/GR-> $<$<COMPILE_LANGUAGE:CXX>:/EHs-c->)
    elseif (UNIX AND NOT APPLE)
        target_compile_options(lunasvg PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti> $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>)
    endif()
endif()

# ==================== Bundled libheif + libde265 + libaom (HEIC/HEIF & AVIF) ====================
if (KPHOTO_ENABLE_HEIF_AVIF)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)

    # 1. libde265 (HEVC / H.265 decoder for HEIC/HEIF)
    set(ENABLE_SDL OFF CACHE BOOL "" FORCE)
    set(ENABLE_DECODER OFF CACHE BOOL "" FORCE)
    set(ENABLE_ENCODER OFF CACHE BOOL "" FORCE)
    set(DISABLE_SSE ON CACHE BOOL "" FORCE)
    set(BUILD_FRAMEWORK OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        libde265
        URL https://github.com/strukturag/libde265/archive/refs/tags/v1.0.15.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_Populate(libde265)
    if (EXISTS "${libde265_SOURCE_DIR}/libde265/util.h")
        file(READ "${libde265_SOURCE_DIR}/libde265/util.h" _de265_util_h)
        string(REPLACE "for each (type var in list)" "for (type var : list)" _de265_util_h_patched "${_de265_util_h}")
        if (NOT _de265_util_h STREQUAL _de265_util_h_patched)
            file(WRITE "${libde265_SOURCE_DIR}/libde265/util.h" "${_de265_util_h_patched}")
        endif()
    endif()
    if (EXISTS "${libde265_SOURCE_DIR}/libde265/CMakeLists.txt")
        file(READ "${libde265_SOURCE_DIR}/libde265/CMakeLists.txt" _de265_cm)
        set(_de265_cm_patched "${_de265_cm}")
        string(REPLACE "if(HAVE_X86)" "if(HAVE_X86 AND NOT DISABLE_SSE)" _de265_cm_patched "${_de265_cm_patched}")
        if (NOT _de265_cm STREQUAL _de265_cm_patched)
            file(WRITE "${libde265_SOURCE_DIR}/libde265/CMakeLists.txt" "${_de265_cm_patched}")
        endif()
    endif()
    add_subdirectory("${libde265_SOURCE_DIR}" "${libde265_BINARY_DIR}" EXCLUDE_FROM_ALL)
    if (TARGET de265)
        target_compile_definitions(de265 PUBLIC LIBDE265_STATIC_BUILD)
    endif()
    if (TARGET x86_sse AND MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        target_compile_options(x86_sse PRIVATE /clang:-msse4.1)
    endif()
    foreach(_de265_tgt IN ITEMS de265 dec265 x86 x86_sse arm encoder algo)
        kphoto_configure_third_party_target(${_de265_tgt})
    endforeach()

    # 2. dav1d (lightweight pure-C 8-bit AV1 decoder for AVIF; zero Meson/Perl/NASM required)
    FetchContent_Declare(
        dav1d
        URL https://code.videolan.org/videolan/dav1d/-/archive/1.5.1/dav1d-1.5.1.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_Populate(dav1d)
    set(_dav1d_gen_dir "${CMAKE_CURRENT_BINARY_DIR}/dav1d_gen")
    file(MAKE_DIRECTORY "${_dav1d_gen_dir}")
    file(WRITE "${_dav1d_gen_dir}/vcs_version.h" "#define DAV1D_VERSION \"1.5.1\"\n")
    set(_dav1d_config_h
        "#pragma once\n"
        "#define ARCH_AARCH64 0\n"
        "#define ARCH_ARM 0\n"
        "#define ARCH_LOONGARCH 0\n"
        "#define ARCH_LOONGARCH32 0\n"
        "#define ARCH_LOONGARCH64 0\n"
        "#define ARCH_PPC64LE 0\n"
        "#define ARCH_RISCV 0\n"
        "#define ARCH_RV32 0\n"
        "#define ARCH_RV64 0\n"
        "#define ARCH_X86 0\n"
        "#define ARCH_X86_32 0\n"
        "#define ARCH_X86_64 0\n"
        "#define CONFIG_8BPC 1\n"
        "#define CONFIG_16BPC 0\n"
        "#define CONFIG_LOG 0\n"
        "#define CONFIG_MACOS_KPERF 0\n"
        "#define ENDIANNESS_BIG 0\n"
        "#define HAVE_ASM 0\n"
        "#define HAVE_C11_GENERIC 1\n"
        "#define TRIM_DSP_FUNCTIONS 1\n"
    )
    if (WIN32)
        list(APPEND _dav1d_config_h
            "#define HAVE_ALIGNED_MALLOC 1\n"
            "#define HAVE_UNISTD_H 0\n"
            "#define HAVE_IO_H 1\n"
            "#define HAVE_PTHREAD_H 0\n"
            "#define HAVE_CLOCK_GETTIME 0\n"
            "#define HAVE_POSIX_MEMALIGN 0\n"
            "#define HAVE_MEMALIGN 0\n"
            "#define HAVE_ALIGNED_ALLOC 0\n"
        )
    else()
        list(APPEND _dav1d_config_h
            "#define HAVE_ALIGNED_MALLOC 0\n"
            "#define HAVE_UNISTD_H 1\n"
            "#define HAVE_IO_H 0\n"
            "#define HAVE_PTHREAD_H 1\n"
            "#define HAVE_CLOCK_GETTIME 1\n"
            "#define HAVE_POSIX_MEMALIGN 1\n"
            "#define HAVE_MEMALIGN 0\n"
            "#define HAVE_ALIGNED_ALLOC 0\n"
        )
    endif()
    string(CONCAT _dav1d_config_str ${_dav1d_config_h})
    file(WRITE "${_dav1d_gen_dir}/config.h" "${_dav1d_config_str}")

    set(_dav1d_common_srcs
        "${dav1d_SOURCE_DIR}/src/cdf.c"
        "${dav1d_SOURCE_DIR}/src/cpu.c"
        "${dav1d_SOURCE_DIR}/src/ctx.c"
        "${dav1d_SOURCE_DIR}/src/data.c"
        "${dav1d_SOURCE_DIR}/src/decode.c"
        "${dav1d_SOURCE_DIR}/src/dequant_tables.c"
        "${dav1d_SOURCE_DIR}/src/getbits.c"
        "${dav1d_SOURCE_DIR}/src/intra_edge.c"
        "${dav1d_SOURCE_DIR}/src/itx_1d.c"
        "${dav1d_SOURCE_DIR}/src/lf_mask.c"
        "${dav1d_SOURCE_DIR}/src/lib.c"
        "${dav1d_SOURCE_DIR}/src/log.c"
        "${dav1d_SOURCE_DIR}/src/mem.c"
        "${dav1d_SOURCE_DIR}/src/msac.c"
        "${dav1d_SOURCE_DIR}/src/obu.c"
        "${dav1d_SOURCE_DIR}/src/pal.c"
        "${dav1d_SOURCE_DIR}/src/picture.c"
        "${dav1d_SOURCE_DIR}/src/qm.c"
        "${dav1d_SOURCE_DIR}/src/ref.c"
        "${dav1d_SOURCE_DIR}/src/refmvs.c"
        "${dav1d_SOURCE_DIR}/src/scan.c"
        "${dav1d_SOURCE_DIR}/src/tables.c"
        "${dav1d_SOURCE_DIR}/src/thread_task.c"
        "${dav1d_SOURCE_DIR}/src/warpmv.c"
        "${dav1d_SOURCE_DIR}/src/wedge.c"
    )
    if (WIN32)
        list(APPEND _dav1d_common_srcs "${dav1d_SOURCE_DIR}/src/win32/thread.c")
    endif()

    set(_dav1d_tmpl_srcs
        "${dav1d_SOURCE_DIR}/src/cdef_apply_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/cdef_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/fg_apply_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/filmgrain_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/ipred_prepare_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/ipred_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/itx_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/lf_apply_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/loopfilter_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/looprestoration_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/lr_apply_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/mc_tmpl.c"
        "${dav1d_SOURCE_DIR}/src/recon_tmpl.c"
    )
    set_source_files_properties(${_dav1d_tmpl_srcs} PROPERTIES COMPILE_DEFINITIONS "BITDEPTH=8")

    add_library(dav1d STATIC ${_dav1d_common_srcs} ${_dav1d_tmpl_srcs})
    set_target_properties(dav1d PROPERTIES C_STANDARD 11)
    target_include_directories(dav1d
        PUBLIC "${dav1d_SOURCE_DIR}/include"
        PRIVATE "${_dav1d_gen_dir}" "${dav1d_SOURCE_DIR}" "${dav1d_SOURCE_DIR}/src" "${dav1d_SOURCE_DIR}/include/dav1d"
    )
    if (MSVC AND NOT CMAKE_C_COMPILER_ID STREQUAL "Clang")
        target_compile_options(dav1d PRIVATE /experimental:c11atomics)
    endif()
    kphoto_configure_third_party_target(dav1d)

    set(_KPHOTO_SAVED_C_FLAGS "${CMAKE_C_FLAGS}")
    set(_KPHOTO_SAVED_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

    # 3. libheif (unified HEIC/HEIF + AVIF container & decoder)
    set(ENABLE_PLUGIN_LOADING OFF CACHE BOOL "" FORCE)
    set(ENABLE_MULTITHREADING_SUPPORT OFF CACHE BOOL "" FORCE)
    set(WITH_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(WITH_GDK_PIXBUF OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(WITH_LIBDE265 ON CACHE BOOL "" FORCE)
    set(WITH_DAV1D ON CACHE BOOL "" FORCE)
    set(WITH_AOM_DECODER OFF CACHE BOOL "" FORCE)
    set(WITH_AOM_ENCODER OFF CACHE BOOL "" FORCE)
    set(WITH_X265 OFF CACHE BOOL "" FORCE)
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
    # Strip encoder-only & 16-bit-output color-conversion ops from libheif (KPhoto only decodes to 8-bit RGBA)
    if (EXISTS "${libheif_SOURCE_DIR}/libheif/color-conversion/colorconversion.cc")
        file(READ "${libheif_SOURCE_DIR}/libheif/color-conversion/colorconversion.cc" _heif_cc)
        set(_heif_cc_patched "${_heif_cc}")
        foreach(_dead_op IN ITEMS
            "ops.emplace_back(std::make_shared<Op_RGB24_32_to_RGB>());"
            "ops.emplace_back(std::make_shared<Op_YCbCr420_to_RGB24>());"
            "ops.emplace_back(std::make_shared<Op_YCbCr420_to_RRGGBBaa>());"
            "ops.emplace_back(std::make_shared<Op_RGB_HDR_to_RRGGBBaa_BE>());"
            "ops.emplace_back(std::make_shared<Op_RGB_to_RRGGBBaa_BE>());"
            "ops.emplace_back(std::make_shared<Op_mono_to_YCbCr420>());"
            "ops.emplace_back(std::make_shared<Op_RRGGBBaa_swap_endianness>());"
            "ops.emplace_back(std::make_shared<Op_RRGGBBaa_BE_to_RGB_HDR>());"
            "ops.emplace_back(std::make_shared<Op_RGB24_32_to_YCbCr>());"
            "ops.emplace_back(std::make_shared<Op_RGB_to_YCbCr<uint8_t>>());"
            "ops.emplace_back(std::make_shared<Op_RGB_to_YCbCr<uint16_t>>());"
            "ops.emplace_back(std::make_shared<Op_RRGGBBxx_HDR_to_YCbCr420>());"
            "ops.emplace_back(std::make_shared<Op_RGB24_32_to_YCbCr444_GBR>());"
            "ops.emplace_back(std::make_shared<Op_drop_alpha_plane>());"
            "ops.emplace_back(std::make_shared<Op_to_hdr_planes>());"
            "ops.emplace_back(std::make_shared<Op_YCbCr444_to_YCbCr420_average<uint8_t>>());"
            "ops.emplace_back(std::make_shared<Op_YCbCr444_to_YCbCr420_average<uint16_t>>());"
            "ops.emplace_back(std::make_shared<Op_YCbCr444_to_YCbCr422_average<uint8_t>>());"
            "ops.emplace_back(std::make_shared<Op_YCbCr444_to_YCbCr422_average<uint16_t>>());"
            "ops.emplace_back(std::make_shared<Op_Any_RGB_to_YCbCr_420_Sharp>());"
        )
            string(REPLACE "${_dead_op}" "// stripped: ${_dead_op}" _heif_cc_patched "${_heif_cc_patched}")
        endforeach()
        if (NOT _heif_cc STREQUAL _heif_cc_patched)
            file(WRITE "${libheif_SOURCE_DIR}/libheif/color-conversion/colorconversion.cc" "${_heif_cc_patched}")
        endif()
    endif()
    # Strip unused HEIF image item types (JPEG/VVC/AVC/JPEG2000/mask/overlay/tiled; keep HEVC/AVIF/Grid/iden)
    if (EXISTS "${libheif_SOURCE_DIR}/libheif/image-items/image_item.cc")
        file(READ "${libheif_SOURCE_DIR}/libheif/image-items/image_item.cc" _heif_ii)
        set(_heif_ii_patched "${_heif_ii}")
        foreach(_dead_item IN ITEMS
            "return std::make_shared<ImageItem_JPEG>(ctx, id);"
            "return std::make_shared<ImageItem_VVC>(ctx, id);"
            "return std::make_shared<ImageItem_AVC>(ctx, id);"
            "return std::make_shared<ImageItem_JPEG2000>(ctx, id);"
            "return std::make_shared<ImageItem_mask>(ctx, id);"
            "return std::make_shared<ImageItem_Overlay>(ctx, id);"
            "return std::make_shared<ImageItem_Tiled>(ctx, id);"
            "return std::make_shared<ImageItem_JPEG>(ctx);"
            "return std::make_shared<ImageItem_VVC>(ctx);"
            "return std::make_shared<ImageItem_JPEG2000>(ctx);"
            "return std::make_shared<ImageItem_mask>(ctx);"
        )
            string(REPLACE "${_dead_item}" "return nullptr; // stripped" _heif_ii_patched "${_heif_ii_patched}")
        endforeach()
        if (NOT _heif_ii STREQUAL _heif_ii_patched)
            file(WRITE "${libheif_SOURCE_DIR}/libheif/image-items/image_item.cc" "${_heif_ii_patched}")
        endif()
    endif()
    # Strip unused HEIF region annotation parsing (region.cc)
    if (EXISTS "${libheif_SOURCE_DIR}/libheif/context.cc")
        file(READ "${libheif_SOURCE_DIR}/libheif/context.cc" _heif_ctx)
        string(REPLACE "if (item_type != fourcc(\"rgan\")) {" "if (true) { // stripped rgan" _heif_ctx_patched "${_heif_ctx}")
        if (NOT _heif_ctx STREQUAL _heif_ctx_patched)
            file(WRITE "${libheif_SOURCE_DIR}/libheif/context.cc" "${_heif_ctx_patched}")
        endif()
    endif()
    foreach(_heif_t IN ITEMS heif heifio)
        if (TARGET ${_heif_t})
            target_compile_definitions(${_heif_t} PUBLIC LIBHEIF_STATIC_BUILD)
            foreach(_prop IN ITEMS COMPILE_DEFINITIONS INTERFACE_COMPILE_DEFINITIONS)
                get_target_property(_heif_defs ${_heif_t} ${_prop})
                if (_heif_defs)
                    list(FILTER _heif_defs EXCLUDE REGEX "^(LIBHEIF_EXPORTS|HAVE_VISIBILITY)(=.*)?$")
                    set_target_properties(${_heif_t} PROPERTIES ${_prop} "${_heif_defs}")
                endif()
            endforeach()
        endif()
    endforeach()
    if (TARGET heifio)
        set_target_properties(heifio PROPERTIES EXCLUDE_FROM_ALL TRUE)
    endif()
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
    target_compile_options(kernetile_sdk PRIVATE /W0 /bigobj $<$<COMPILE_LANGUAGE:CXX>:/GR-> $<$<COMPILE_LANGUAGE:CXX>:/EHs-c->)
    if (NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        set_target_properties(kernetile_sdk PROPERTIES STATIC_LIBRARY_OPTIONS "$<$<CONFIG:Release>:/LTCG>")
    endif()
elseif (UNIX AND NOT APPLE)
    target_compile_options(kernetile_sdk PRIVATE -w $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti> $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(KPHOTO_PANGOCAIRO REQUIRED IMPORTED_TARGET pangocairo)
    target_link_libraries(kernetile_sdk PUBLIC PkgConfig::KPHOTO_PANGOCAIRO X11 pthread dl m)
endif()

# ==================== KPhoto Codec Library ====================
add_library(kphoto_codecs STATIC
    src/codec/exif_parser.cpp
    src/codec/gif_codec.cpp
    src/codec/icc_profile.cpp
    src/codec/apng_codec.cpp
    src/codec/jpeg_turbo_codec.cpp
    src/codec/tiff_codec.cpp
    src/codec/heif_avif_codec.cpp
    src/codec/classic_codecs.cpp
    src/codec/svg_codec.cpp
    src/codec/texture_codecs.cpp
    src/codec/image_encoder.cpp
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
    $<$<BOOL:${KPHOTO_ENABLE_LUNASVG}>:KPHOTO_HAS_LUNASVG=1>
)
if (KPHOTO_ENABLE_WEBP)
    target_link_libraries(kphoto_codecs PRIVATE webpdecoder webpdemux)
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
if (KPHOTO_ENABLE_LUNASVG)
    target_link_libraries(kphoto_codecs PRIVATE lunasvg)
endif()
if (KPHOTO_ENABLE_HEIF_AVIF)
    target_link_libraries(kphoto_codecs PRIVATE heif)
    target_include_directories(kphoto_codecs PRIVATE
        "${libheif_SOURCE_DIR}/libheif/api"
        "${libheif_BINARY_DIR}"
    )
endif()
if (MSVC)
    target_compile_options(kphoto_codecs PRIVATE /bigobj $<$<COMPILE_LANGUAGE:CXX>:/GR-> $<$<COMPILE_LANGUAGE:CXX>:/EHs-c->)
elseif (UNIX AND NOT APPLE)
    target_compile_options(kphoto_codecs PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti> $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>)
endif()

# ==================== KPhoto Executable ====================
set(KPHOTO_SOURCES
    src/main.cpp
    src/app/crash_handler.cpp
    src/app/file_assoc.cpp
    src/app/image_loader.cpp
    src/app/photo_app.cpp
    src/app/platform_utils.cpp
    src/app/settings_state.cpp
    src/app/settings_page.cpp
    src/viewer/info_dialog.cpp
    src/viewer/photo_canvas.cpp
    src/viewer/photo_chrome.cpp
    src/viewer/photo_filmstrip.cpp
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
    target_compile_options(KPhoto PRIVATE /bigobj $<$<COMPILE_LANGUAGE:CXX>:/GR-> $<$<COMPILE_LANGUAGE:CXX>:/EHs-c->)
    target_link_options(KPhoto PRIVATE
        "/SUBSYSTEM:WINDOWS"
        "/ENTRY:mainCRTStartup"
        $<$<CONFIG:Release>:/NODEFAULTLIB:libucrt.lib>
        $<$<CONFIG:Release>:ucrt.lib>
    )
elseif (UNIX AND NOT APPLE)
    target_compile_options(KPhoto PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti> $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>)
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

