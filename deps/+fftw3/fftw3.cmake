#
# FFTW3 — single-precision float build (matches Android kit / SDRIAK usage).
# Built with the SIMD kernels of the target CPU, see patch_fftw3.cmake.
#
# Hash sourced from https://www.fftw.org/release-notes.html — verify on first
# successful build and pin if it diverges.
#
# The build tree repeats the patch step only when its command changes. With the
# checksum in the command, an existing tree picks up a new patch.
file(GLOB _fftw3_patches "${CMAKE_CURRENT_LIST_DIR}/*.patch")
set(_fftw3_checksum "")
foreach (_patch ${_fftw3_patches})
    file(SHA256 "${_patch}" _sum)
    string(APPEND _fftw3_checksum "${_sum}")
endforeach ()
string(SHA256 _fftw3_checksum "${_fftw3_checksum}")

add_cmake_project(fftw3
    URL https://www.fftw.org/fftw-3.3.10.tar.gz
    URL_HASH SHA256=56c932549852cddcfafdab3820b0200c7742675be92179e59e6215b340e26467
    PATCH_COMMAND ${CMAKE_COMMAND} -DSRC=<SOURCE_DIR> -DPATCHES=${_fftw3_checksum} -P ${CMAKE_CURRENT_LIST_DIR}/patch_fftw3.cmake
    CMAKE_ARGS
        -DENABLE_FLOAT=ON
        -DENABLE_SIMD=ON
        -DBUILD_TESTS=OFF
        -DDISABLE_FORTRAN=ON
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON
)

# Upstream installs Config.cmake under lib/cmake/fftw3f/ (single-precision
# package name) — recipe-name-keyed REQUIRES_CONFIG would mis-look-up, and
# the codebase consumes FFTW via FFTW_LIBRARIES pre-feed (see deps/CMakeLists.txt),
# not find_package(fftw3). File-existence probes are sufficient here.
sdrpp_validate_dep(fftw3
    TARGET    FFTW3::fftw3f
    LIB_NAMES fftw3f
    DLL_NAMES fftw3f.dll
    HEADER    fftw3.h)
