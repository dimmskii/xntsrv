# Builds the XNTsrv Windows programs.  The Linux-side bridge has its own
# Makefile in bridge/.
cmake_minimum_required(VERSION 3.20)
project(xntsrv LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# All programs land in one folder; they locate each other by sitting side by side.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# The version: MAJOR.MINOR.PATCH from XNTSRV_VERSION in common/xntsrv-common.h,
# BUILD from CI (see common/xntsrv-build.h.in for what the numbers mean).
file(STRINGS common/xntsrv-common.h version_line REGEX "#define XNTSRV_VERSION L\"[0-9]+\\.[0-9]+\\.[0-9]+\"")
if(NOT version_line MATCHES "\"([0-9]+)\\.([0-9]+)\\.([0-9]+)\"")
  message(FATAL_ERROR "cannot read XNTSRV_VERSION from common/xntsrv-common.h")
endif()
set(XNTSRV_VERSION_MAJOR ${CMAKE_MATCH_1})
set(XNTSRV_VERSION_MINOR ${CMAKE_MATCH_2})
set(XNTSRV_VERSION_PATCH ${CMAKE_MATCH_3})
set(XNTSRV_VERSION_TEXT "${CMAKE_MATCH_1}.${CMAKE_MATCH_2}.${CMAKE_MATCH_3}")
set(XNTSRV_BUILD "0" CACHE STRING "Build number, 0-9999 (0: built outside CI)")
set(XNTSRV_COMMIT "local" CACHE STRING "The commit built, as a short hash")
if(NOT XNTSRV_BUILD MATCHES "^[0-9]+$" OR XNTSRV_BUILD GREATER 9999)
  message(FATAL_ERROR "XNTSRV_BUILD must be a number from 0 to 9999")
endif()
math(EXPR XNTSRV_BUILD_NUMBER "${XNTSRV_BUILD}")
string(LENGTH "${XNTSRV_BUILD_NUMBER}" build_digits)
math(EXPR build_pad "4 - ${build_digits}")
string(REPEAT "0" ${build_pad} build_zeros)
set(XNTSRV_BUILD_TEXT "${build_zeros}${XNTSRV_BUILD_NUMBER}")
configure_file(common/xntsrv-build.h.in ${CMAKE_BINARY_DIR}/generated/xntsrv-build.h @ONLY)
message(STATUS "XNTsrv ${XNTSRV_VERSION_TEXT}.${XNTSRV_BUILD_TEXT} (${XNTSRV_COMMIT})")

# xntsrv_program(<name> <source> [WIN32] [more sources])
function(xntsrv_program name source)
  add_executable(${name} ${ARGN} ${source} ${CMAKE_SOURCE_DIR}/common/version.rc)
  # The generated build header, and xntsrv.ico for version.rc.
  target_include_directories(${name} PRIVATE ${CMAKE_BINARY_DIR}/generated ${CMAKE_SOURCE_DIR})
  target_link_libraries(${name} PRIVATE bcrypt shell32 ole32 oleaut32 advapi32 user32 gdi32 ws2_32 iphlpapi wtsapi32 userenv)
  if(MSVC)
    target_compile_options(${name} PRIVATE /W4 /WX /utf-8)
    # Static C runtime: single files with no redistributable to install.
    set_property(TARGET ${name} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  else()
    target_compile_options(${name} PRIVATE -Wall -Wextra -Werror)
    target_link_options(${name} PRIVATE -municode -static)
  endif()
endfunction()

# OpenSSL for the encrypted routes (xntsrv-service), linked in statically:
# an OpenSSL 3.5 or later built with no-shared, with include/ and lib/ under
# XNTSRV_OPENSSL.  build/build-openssl.cmd makes one from the openssl/
# folder at the top of this repository.
set(XNTSRV_OPENSSL "" CACHE PATH "OpenSSL 3.5+ built statically (include/ and lib/ below it)")
if(NOT XNTSRV_OPENSSL OR NOT EXISTS "${XNTSRV_OPENSSL}/include/openssl/ssl.h")
  message(FATAL_ERROR "Set XNTSRV_OPENSSL to a static OpenSSL 3.5+ build (see xntsrv/build/build-openssl.cmd)")
endif()
add_library(xntsrv_openssl INTERFACE)
target_include_directories(xntsrv_openssl SYSTEM INTERFACE "${XNTSRV_OPENSSL}/include")
if(MSVC)
  target_link_libraries(xntsrv_openssl INTERFACE "${XNTSRV_OPENSSL}/lib/libssl.lib" "${XNTSRV_OPENSSL}/lib/libcrypto.lib" crypt32 ws2_32 user32 advapi32)
else()
  target_link_libraries(xntsrv_openssl INTERFACE "${XNTSRV_OPENSSL}/lib/libssl.a" "${XNTSRV_OPENSSL}/lib/libcrypto.a" crypt32 ws2_32 user32 advapi32)
endif()

enable_testing()
add_subdirectory(launcher)
add_subdirectory(tools)
add_subdirectory(appearance)
add_subdirectory(wizard)
