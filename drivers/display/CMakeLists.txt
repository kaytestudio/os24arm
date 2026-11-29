# drivers/display/CMakeLists.txt - HiDPI display driver

# Freestanding C11 translation units, no heap: discovery (gop_hook,
# simplefb), display identification (edid, ddc_gpio), scaling
# (hidpi_display), AArch64 MMU setup (arm64_fb_mmu.h) and rendering
# (fb_blit, fb_damage, fb_glyph). See docs/display-driver.md.
add_library(hidpi_display STATIC
        hidpi_display.c
        edid.c
        ddc_gpio.c
        gop_hook.c
        simplefb.c
        fb_blit.c
        fb_damage.c
        fb_glyph.c
)

target_include_directories(hidpi_display PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_SOURCE_DIR}/kernel/include
)

target_compile_options(hidpi_display PRIVATE
        -Wall
        -Wextra
        -Wpedantic
        -Werror
        -ffreestanding
)
