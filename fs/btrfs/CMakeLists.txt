# fs/btrfs/CMakeLists.txt - btrfs file system driver

add_library(btrfs STATIC btrfs.c btrfs_write.c)

target_include_directories(btrfs PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/kernel/include
)

target_compile_options(btrfs PRIVATE
        -Wall
        -Wextra
        -Werror=implicit-function-declaration
)

install(FILES btrfs.h btrfs_disk.h btrfs_internal.h
        DESTINATION ${CMAKE_SOURCE_DIR}/kernel/include/fs
)
