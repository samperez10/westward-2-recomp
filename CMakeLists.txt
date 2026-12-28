cmake_minimum_required(VERSION 3.22)
project(westward2_recomp C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(WW_GEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/generated" CACHE PATH
    "Directory produced by tools/ww2_lift.py")
set(WW_ASSETS "" CACHE PATH "Retail Westward II directory (host tests only)")

file(GLOB WW_LIFTED_SRCS "${WW_GEN_DIR}/exe/recomp_*.c")

if(NOT WW_LIFTED_SRCS)
    message(FATAL_ERROR
        "No lifted code in ${WW_GEN_DIR}/exe.\n"
        "Generate it first:\n"
        "  python3 tools/verify_assets.py --dir \"<retail dir>\"\n"
        "  python3 tools/ww2_lift.py <retail dir>/Westward_II.exe -o generated\n"
        "See docs/plan.md, phase 0.")
endif()

file(GLOB WW_RUNTIME_SRCS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/*.c")

add_library(ww2_core STATIC ${WW_LIFTED_SRCS} ${WW_RUNTIME_SRCS})

target_include_directories(ww2_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party"
    "${WW_GEN_DIR}"
    "${WW_GEN_DIR}/exe")

# Lifted x86 is aliasing-hostile by construction; do not relax this.
target_compile_options(ww2_core PRIVATE
    -O2
    -fno-strict-aliasing
    -fomit-frame-pointer
    -Wno-unused-variable
    -Wno-unused-label
    -Wno-unused-function
    -Wno-unused-but-set-variable)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/host.c")
    enable_testing()
    add_executable(ww2_host tests/host.c)
    target_link_libraries(ww2_host PRIVATE ww2_core z m dl pthread EGL GL)
    # keep symbols so a guest fault reports the lifted function name
    target_link_options(ww2_host PRIVATE -rdynamic)
    if(WW_ASSETS)
        add_test(NAME ww2_boot
            COMMAND ww2_host --assets "${WW_ASSETS}"
                             --image "${WW_GEN_DIR}/exe/image.bin"
                             --save "${CMAKE_BINARY_DIR}/test_saves"
                             --frames 600)
    endif()
endif()
