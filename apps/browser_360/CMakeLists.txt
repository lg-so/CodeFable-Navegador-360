cmake_minimum_required(VERSION 3.25)
project(CodeFableNavegador360 C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(CF_XSDK_HAS_KEYSTROKE_EX "Ativa suporte a XamInputGetKeystrokeEx (requer patch no XSDK)" ON)

set(CF_QUICKJS_DIR "" CACHE PATH "Diretorio fonte do QuickJS-NG (MIT)")
set(CF_CURL_DIR "" CACHE PATH "Diretorio fonte do curl-xenon")
set(CF_STB_DIR "" CACHE PATH "Diretorio contendo stb_image.h e stb_truetype.h (MIT/PD)")
set(CF_LIBWEBP_DIR "" CACHE PATH "Diretorio fonte do libwebp (BSD-3)")
set(CF_NANOSVG_DIR "" CACHE PATH "Diretorio contendo nanosvg.h e nanosvgrast.h (zlib)")
set(CF_DR_LIBS_DIR "" CACHE PATH "Diretorio contendo dr_wav.h e dr_mp3.h (MIT-0)")
set(CF_PL_MPEG_DIR "" CACHE PATH "Diretorio contendo pl_mpeg.h (MIT)")
set(CF_ZLIB_DIR "" CACHE PATH "Diretorio fonte opcional do zlib (para PDF FlateDecode)")
set(CF_FFMPEG_PREFIX "" CACHE PATH "Prefixo instalado do FFmpeg LGPL-2.1 (include + lib)")
set(CF_WASM3_DIR "" CACHE PATH "Diretorio fonte do wasm3 (MIT)")

if(NOT CF_QUICKJS_DIR OR NOT EXISTS "${CF_QUICKJS_DIR}/quickjs.c")
    message(FATAL_ERROR "Defina -DCF_QUICKJS_DIR apontando para o fonte do QuickJS-NG")
endif()

# 1. QuickJS-NG (ES2023, MIT)
add_library(cf_quickjs STATIC
    "${CF_QUICKJS_DIR}/quickjs.c"
    "${CF_QUICKJS_DIR}/libregexp.c"
    "${CF_QUICKJS_DIR}/libunicode.c"
    "${CF_QUICKJS_DIR}/cutils.c"
    "${CF_QUICKJS_DIR}/dtoa.c"
)
target_include_directories(cf_quickjs PUBLIC "${CF_QUICKJS_DIR}")
target_compile_definitions(cf_quickjs PRIVATE CONFIG_VERSION="2026" _GNU_SOURCE)
target_compile_options(cf_quickjs PRIVATE
    -include "${CMAKE_CURRENT_SOURCE_DIR}/cf_qjs_newlib_compat.h"
    -Wno-unused-parameter -Wno-sign-compare -Wno-implicit-fallthrough
)

# 2. mbedtls-xenon (via MbedTLS_DIR) + curl-xenon (com WebSockets WS/WSS)
if(CF_CURL_DIR AND EXISTS "${CF_CURL_DIR}/CMakeLists.txt")
    find_package(MbedTLS REQUIRED)
    set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_WEBSOCKETS OFF CACHE BOOL "" FORCE)
    set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    add_subdirectory("${CF_CURL_DIR}" "${CMAKE_BINARY_DIR}/curl" EXCLUDE_FROM_ALL)
    set(CF_HAS_CURL 1)
else()
    set(CF_HAS_CURL 0)
endif()

# 3. libwebpdecoder (BSD-3-Clause)
if(CF_LIBWEBP_DIR AND EXISTS "${CF_LIBWEBP_DIR}/CMakeLists.txt")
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
    set(WEBP_ENABLE_SIMD OFF CACHE BOOL "" FORCE)
    set(WEBP_USE_THREAD OFF CACHE BOOL "" FORCE)
    add_subdirectory("${CF_LIBWEBP_DIR}" "${CMAKE_BINARY_DIR}/libwebp" EXCLUDE_FROM_ALL)
    set(CF_HAS_WEBP 1)
else()
    set(CF_HAS_WEBP 0)
endif()

if(CF_STB_DIR AND EXISTS "${CF_STB_DIR}/stb_image.h")
    set(CF_HAS_STB 1)
else()
    set(CF_HAS_STB 0)
endif()

if(CF_STB_DIR AND EXISTS "${CF_STB_DIR}/stb_truetype.h")
    set(CF_HAS_STB_TTF 1)
else()
    set(CF_HAS_STB_TTF 0)
endif()

if(CF_NANOSVG_DIR AND EXISTS "${CF_NANOSVG_DIR}/nanosvg.h")
    set(CF_HAS_NANOSVG 1)
else()
    set(CF_HAS_NANOSVG 0)
endif()

if(CF_DR_LIBS_DIR AND EXISTS "${CF_DR_LIBS_DIR}/dr_wav.h")
    set(CF_HAS_DR_LIBS 1)
else()
    set(CF_HAS_DR_LIBS 0)
endif()

if(CF_PL_MPEG_DIR AND EXISTS "${CF_PL_MPEG_DIR}/pl_mpeg.h")
    set(CF_HAS_PL_MPEG 1)
else()
    set(CF_HAS_PL_MPEG 0)
endif()

if(CF_ZLIB_DIR AND EXISTS "${CF_ZLIB_DIR}/inflate.c")
    add_library(cf_zlib STATIC
        "${CF_ZLIB_DIR}/adler32.c"
        "${CF_ZLIB_DIR}/crc32.c"
        "${CF_ZLIB_DIR}/inffast.c"
        "${CF_ZLIB_DIR}/inflate.c"
        "${CF_ZLIB_DIR}/inftrees.c"
        "${CF_ZLIB_DIR}/uncompr.c"
        "${CF_ZLIB_DIR}/zutil.c"
    )
    target_include_directories(cf_zlib PUBLIC "${CF_ZLIB_DIR}")
    set(CF_HAS_ZLIB 1)
else()
    set(CF_HAS_ZLIB 0)
endif()

if(CF_FFMPEG_PREFIX AND EXISTS "${CF_FFMPEG_PREFIX}/lib/libavcodec.a")
    set(CF_HAS_FFMPEG 1)
else()
    set(CF_HAS_FFMPEG 0)
endif()

if(CF_WASM3_DIR AND EXISTS "${CF_WASM3_DIR}/source/m3_core.c")
    file(GLOB CF_WASM3_SRCS "${CF_WASM3_DIR}/source/*.c")
    add_library(cf_wasm3 STATIC ${CF_WASM3_SRCS})
    target_include_directories(cf_wasm3 PUBLIC "${CF_WASM3_DIR}/source")
    target_compile_definitions(cf_wasm3 PRIVATE d_m3HasFloat=1 d_m3MaxLinearMemoryPages=64)
    target_compile_options(cf_wasm3 PRIVATE -Wno-unused-parameter -Wno-sign-compare -Wno-unused-variable -Wno-implicit-fallthrough)
    set(CF_HAS_WASM3 1)
else()
    set(CF_HAS_WASM3 0)
endif()

add_executable(CodeFableNavegador360
    ../../src/core/cf_input.c
    ../../src/core/cf_cache.c
    ../../src/core/cf_cookies.c
    ../../src/core/cf_storage.c
    ../../src/core/cf_idb.c
    ../../src/core/cf_history.c
    ../../src/core/cf_session.c
    ../../src/core/cf_shortcuts.c
    ../../src/core/cf_downloads.c
    ../../src/core/cf_security.c
    ../../src/core/cf_tabs.c
    ../../src/core/cf_shell.c
    ../../src/engine/cf_image.c
    ../../src/engine/cf_dom.c
    ../../src/engine/cf_ws.c
    ../../src/engine/cf_async_net.c
    ../../src/engine/cf_wasm.c
    ../../src/engine/cf_js.c
    ../../src/engine/cf_pdf.c
    ../../src/engine/cf_net.c
    ../../src/engine/cf_media.c
    ../../src/engine/cf_reader.c
    ../../src/engine/cf_async_loader.c
    ../../src/ui/cf_font.c
    ../../src/ui/cf_render.c
    ../../src/platform/xbox360/cf_xsdk_input.c
    ../../src/platform/xbox360/cf_xsdk_browser_main.c
)

target_include_directories(CodeFableNavegador360 PRIVATE
    ../../src/core
    ../../src/engine
    ../../src/ui
    ../../src/platform
    $<$<BOOL:${CF_HAS_STB}>:${CF_STB_DIR}>
    $<$<BOOL:${CF_HAS_WEBP}>:${CF_LIBWEBP_DIR}/src>
    $<$<BOOL:${CF_HAS_NANOSVG}>:${CF_NANOSVG_DIR}>
    $<$<BOOL:${CF_HAS_DR_LIBS}>:${CF_DR_LIBS_DIR}>
    $<$<BOOL:${CF_HAS_PL_MPEG}>:${CF_PL_MPEG_DIR}>
    $<$<BOOL:${CF_HAS_FFMPEG}>:${CF_FFMPEG_PREFIX}/include>
)

target_compile_definitions(CodeFableNavegador360 PRIVATE
    CF_TARGET_XBOX360_XSDK=1
    $<$<BOOL:${CF_XSDK_HAS_KEYSTROKE_EX}>:CF_XSDK_HAS_KEYSTROKE_EX=1>
    $<$<BOOL:${CF_HAS_CURL}>:CF_ENABLE_LIBCURL=1>
    $<$<BOOL:${CF_HAS_STB}>:CF_ENABLE_STB_IMAGE=1>
    $<$<BOOL:${CF_HAS_STB_TTF}>:CF_ENABLE_STB_TRUETYPE=1>
    $<$<BOOL:${CF_HAS_WEBP}>:CF_ENABLE_LIBWEBP=1>
    $<$<BOOL:${CF_HAS_NANOSVG}>:CF_ENABLE_NANOSVG=1>
    $<$<BOOL:${CF_HAS_DR_LIBS}>:CF_ENABLE_DR_LIBS=1>
    $<$<BOOL:${CF_HAS_PL_MPEG}>:CF_ENABLE_PL_MPEG=1>
    $<$<BOOL:${CF_HAS_ZLIB}>:CF_ENABLE_ZLIB=1>
    $<$<BOOL:${CF_HAS_FFMPEG}>:CF_ENABLE_FFMPEG=1>
    $<$<BOOL:${CF_HAS_WASM3}>:CF_ENABLE_WASM3=1>
)

target_link_libraries(CodeFableNavegador360 PRIVATE
    cf_quickjs
    $<$<BOOL:${CF_HAS_CURL}>:CURL::libcurl>
    $<$<BOOL:${CF_HAS_WEBP}>:webpdecoder>
    $<$<BOOL:${CF_HAS_ZLIB}>:cf_zlib>
    $<$<BOOL:${CF_HAS_WASM3}>:cf_wasm3>
    $<$<BOOL:${CF_HAS_FFMPEG}>:${CF_FFMPEG_PREFIX}/lib/libavformat.a>
    $<$<BOOL:${CF_HAS_FFMPEG}>:${CF_FFMPEG_PREFIX}/lib/libavcodec.a>
    $<$<BOOL:${CF_HAS_FFMPEG}>:${CF_FFMPEG_PREFIX}/lib/libswscale.a>
    $<$<BOOL:${CF_HAS_FFMPEG}>:${CF_FFMPEG_PREFIX}/lib/libswresample.a>
    $<$<BOOL:${CF_HAS_FFMPEG}>:${CF_FFMPEG_PREFIX}/lib/libavutil.a>
    m
)

if(COMMAND xsdk_add_xex)
    xsdk_add_xex(CodeFableNavegador360
        TITLE_ID 0x43464E33
        NAME "CodeFable Navegador 360"
        VERSION 1.0.0.0
    )
endif()
