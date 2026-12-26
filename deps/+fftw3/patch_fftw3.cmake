#
# Run with -DSRC=<source-dir> -P this-script.
#
# Adds the ENABLE_SIMD option. Upstream's CMake build knows no NEON, and it
# compiles the whole library for the highest x86 level it is given, so the
# result would not run on older CPUs.
#
include(${CMAKE_CURRENT_LIST_DIR}/../cmake/patch_helpers.cmake)

patch_apply_git_or_fail("${SRC}" "${CMAKE_CURRENT_LIST_DIR}/0001-simd-kernels.patch")
