# The IFS drivers linked into the kernel (registered in kernel/src/main.c)

add_subdirectory(ext4)
add_subdirectory(btrfs)
add_subdirectory(f2fs)
add_subdirectory(hpfs)

add_library(filesystems INTERFACE)
target_link_libraries(filesystems INTERFACE ext4 btrfs f2fs hpfs)
