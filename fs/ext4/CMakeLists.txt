# fs/ext4/CMakeLists.txt - ext4 file system driver

add_library(ext4 STATIC ext4.c ext4_write.c)

target_include_directories(ext4 PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/kernel/include
)

target_compile_options(ext4 PRIVATE
        -Wall
        -Wextra
        -Werror=implicit-function-declaration
)

install(FILES ext4.h ext4_internal.h
        DESTINATION ${CMAKE_SOURCE_DIR}/kernel/include/fs
)
