# The host tools that build LX executables and DLLs, as a standalone build.

cmake_minimum_required(VERSION 3.10)
project(lx_tools C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_compile_options(-Wall -Wextra -O2)

add_library(lxlib STATIC
        lxbuilder.c
        lxformat.h
)

target_include_directories(lxlib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

add_executable(lxbuild
        lxbuild.c
)
target_link_libraries(lxbuild lxlib)

add_executable(makeexe
        makeexe.c
)
target_link_libraries(makeexe lxlib)

add_executable(makedll
        makedll.c
)
target_link_libraries(makedll lxlib)

# The tests wrap one AArch64 RET (0xD65F03C0, little-endian) as an EXE and a DLL.
add_custom_command(
        OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/test_code.bin
        COMMAND printf "\\xC0\\x03\\x5F\\xD6" > ${CMAKE_CURRENT_BINARY_DIR}/test_code.bin
        COMMENT "Generating test binary code"
        VERBATIM
)

add_custom_target(test-exe
        COMMAND lxbuild -o TEST.EXE --entry 0 --stack 64 ${CMAKE_CURRENT_BINARY_DIR}/test_code.bin
        DEPENDS lxbuild ${CMAKE_CURRENT_BINARY_DIR}/test_code.bin
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "Creating test executable TEST.EXE"
)

add_custom_target(test-dll
        COMMAND lxbuild -t dll -o TEST.DLL -n TEST --export TestFunc:0 ${CMAKE_CURRENT_BINARY_DIR}/test_code.bin
        DEPENDS lxbuild ${CMAKE_CURRENT_BINARY_DIR}/test_code.bin
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
        COMMENT "Creating test DLL TEST.DLL"
)

add_custom_target(test-lx
        DEPENDS test-exe test-dll
        COMMENT "Running LX builder tests"
)

install(TARGETS lxbuild makeexe makedll
        RUNTIME DESTINATION bin
)
