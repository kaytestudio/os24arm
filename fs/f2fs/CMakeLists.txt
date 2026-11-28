# fs/f2fs/CMakeLists.txt - f2fs file system driver

add_library(f2fs STATIC f2fs.c f2fs_write.c)

target_include_directories(f2fs PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/kernel/include
)

target_compile_options(f2fs PRIVATE
        -Wall
        -Wextra
        -Werror=implicit-function-declaration
)

install(FILES f2fs.h f2fs_disk.h f2fs_internal.h
        DESTINATION ${CMAKE_SOURCE_DIR}/kernel/include/fs
)
