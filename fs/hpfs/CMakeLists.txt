# fs/hpfs/CMakeLists.txt - the HPFS driver

add_library(hpfs STATIC hpfs.c)

target_include_directories(hpfs PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/kernel/include
)

target_compile_options(hpfs PRIVATE
        -Wall
        -Wextra
        -Werror=implicit-function-declaration
)
