#
# Run with -DSRC=<source-dir> -P this-script.
#
# Adds the ENABLE_SIMD option. Upstream's CMake build knows no NEON, and it
# compiles the whole library for the highest x86 level it is given, so the
# result would not run on older CPUs. FFTW also takes a CPU with AVX2 but
# without FMA for one that runs its AVX2 kernels; the second patch checks both.
#
include(${CMAKE_CURRENT_LIST_DIR}/../cmake/patch_helpers.cmake)

patch_apply_git_or_fail("${SRC}" "${CMAKE_CURRENT_LIST_DIR}/0001-simd-kernels.patch")
patch_apply_git_or_fail("${SRC}" "${CMAKE_CURRENT_LIST_DIR}/0002-avx2-requires-fma.patch")
