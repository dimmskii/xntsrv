# Builds the XNTsrv Windows programs.  The Linux-side bridge has its own
# Makefile in bridge/.
cmake_minimum_required(VERSION 3.20)
project(xntsrv LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# All programs land in one folder; they locate each other by sitting side by side.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# xntsrv_program(<name> <source> [WIN32])
function(xntsrv_program name source)
  add_executable(${name} ${ARGN} ${source})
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
