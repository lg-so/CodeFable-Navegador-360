cmake_minimum_required(VERSION 3.25)
project(CodeFableDiag360 C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(CF_XSDK_HAS_KEYSTROKE_EX "Ativa suporte a XamInputGetKeystrokeEx (requer patch no XSDK)" OFF)

add_executable(CodeFableDiag360
    ../../src/core/cf_input.c
    ../../src/platform/xbox360/cf_xsdk_input.c
    ../../src/platform/xbox360/cf_xsdk_diag_main.c
)

target_include_directories(CodeFableDiag360 PRIVATE
    ../../src/core
    ../../src/platform
)

target_compile_definitions(CodeFableDiag360 PRIVATE
    CF_TARGET_XBOX360_XSDK=1
    $<$<BOOL:${CF_XSDK_HAS_KEYSTROKE_EX}>:CF_XSDK_HAS_KEYSTROKE_EX=1>
)

if(COMMAND xsdk_add_xex)
    xsdk_add_xex(CodeFableDiag360
        TITLE_ID 0x43463336
        NAME "CodeFable Diagnostico 360"
        VERSION 0.1.0.0
    )
endif()
