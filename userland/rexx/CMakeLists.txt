# The early REXX interpreter. Not part of the build (the top-level
# CMakeLists.txt doesn't add it): userland/apps/rexx.c is the REXX in use.
# It also needs kputc()/kputs(), which nothing defines yet.

add_library(rexx STATIC
        lexer.c
        parser.c
        eval.c
        runtime.c
        rexx_api.c
        orexx.c
)

target_include_directories(rexx PRIVATE
        ${PROJECT_SOURCE_DIR}/os2api
        ${PROJECT_SOURCE_DIR}/kernel/include
)

target_compile_features(rexx PRIVATE c_std_11)

target_compile_options(rexx PRIVATE
        -ffreestanding
        -fno-builtin
        -O2
)