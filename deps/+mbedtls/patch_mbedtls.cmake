#
# Run with -DSRC=<source-dir> -P this-script.
#
# Enable the pthread mutexes. curl keeps one random generator for the whole
# process, and SDRIAK runs transfers on several threads at once. Without the
# mutexes they reseed the generator concurrently and free its hash context
# twice. The PSA key store behind TLS 1.3 needs them as well.
#
# This edits the stock configuration header instead of using
# sdriak_user_config.h, because the options add members to public structures.
# curl allocates these structures but sees only the installed headers, not the
# definitions that name the user configuration file.
#
include(${CMAKE_CURRENT_LIST_DIR}/../cmake/patch_helpers.cmake)

set(_config "${SRC}/include/mbedtls/mbedtls_config.h")
file(READ "${_config}" _content)
set(_original "${_content}")
foreach (_option MBEDTLS_THREADING_C MBEDTLS_THREADING_PTHREAD)
    patch_replace_or_fail(_content "\n//#define ${_option}" "\n#define ${_option}")
endforeach ()
# An untouched timestamp spares a rebuild when the patch step runs again.
if (NOT _content STREQUAL _original)
    file(WRITE "${_config}" "${_content}")
    message(STATUS "Patched ${_config}")
endif ()
