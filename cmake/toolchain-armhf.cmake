cmake_minimum_required(VERSION 3.16)

# Cross-compile toolchain for the Raspberry Pi 3B+ appliance (armhf, Raspberry
# Pi OS Bookworm). Usage from an x86_64/arm64 host with a Bookworm armhf
# sysroot available (see docs/image-build.md#cross-compilation):
#
#   cmake -B build-pi -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-armhf.cmake \
#         -DGEISS4PI_SYSROOT=/path/to/armhf-sysroot -DGEISS4PI_PLATFORM=SDL
#   cmake --build build-pi -j
#
# Building a proper sysroot (rsync'd from a real Pi, or via a tool like
# `pi-gen`'s rootfs, or `multistrap`) is left to the developer; this file only
# wires CMake to use it once it exists. Not yet validated against a real
# sysroot -- please report any path/triplet issues found in practice.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

if(NOT DEFINED GEISS4PI_SYSROOT)
  message(FATAL_ERROR "Set -DGEISS4PI_SYSROOT=/path/to/armhf-sysroot (a copy of the Pi's / with -dev packages installed)")
endif()

set(CMAKE_SYSROOT "${GEISS4PI_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH "${GEISS4PI_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Standard Debian/Raspberry Pi OS armhf cross-compiler triplet (from
# `sudo apt install crossbuild-essential-armhf` on a Debian/Ubuntu host).
find_program(GEISS4PI_ARM_GCC arm-linux-gnueabihf-gcc)
find_program(GEISS4PI_ARM_GXX arm-linux-gnueabihf-g++)
if(GEISS4PI_ARM_GCC AND GEISS4PI_ARM_GXX)
  set(CMAKE_C_COMPILER "${GEISS4PI_ARM_GCC}")
  set(CMAKE_CXX_COMPILER "${GEISS4PI_ARM_GXX}")
else()
  message(WARNING "arm-linux-gnueabihf-gcc/g++ not found on PATH -- install crossbuild-essential-armhf")
endif()

# pkg-config must resolve .pc files from the sysroot, not the host.
set(ENV{PKG_CONFIG_LIBDIR} "${GEISS4PI_SYSROOT}/usr/lib/arm-linux-gnueabihf/pkgconfig:${GEISS4PI_SYSROOT}/usr/lib/pkgconfig:${GEISS4PI_SYSROOT}/usr/share/pkgconfig")
set(ENV{PKG_CONFIG_SYSROOT_DIR} "${GEISS4PI_SYSROOT}")
