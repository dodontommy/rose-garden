# The free clip encoder (app/src/clip_webm.cpp; docs/notes/findings.md, "Clips"), where the system has none of its own:
# libvpx's VP8 and libopus, both fetched at pinned releases, checked by SHA-256 and built from source, linked
# statically. Included by app/CMakeLists.txt; makes the targets rg-vpx and opus.
include(ExternalProject)
include(FetchContent)

# libopus 1.5.2 (BSD-3-Clause; the patent licences of its contributors are royalty-free), its own CMake build.
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
FetchContent_Declare(opus
  URL https://github.com/xiph/opus/releases/download/v1.5.2/opus-1.5.2.tar.gz
  URL_HASH SHA256=65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(opus)

# libvpx 1.17.0 (BSD-3-Clause, with Google's royalty-free patent grant in its PATENTS), the release's commit
# 6df3ec34557879fff673706f4a1d9fbd0f3a6f0e. Its own build (a configure script and make, which need a POSIX shell, make
# and perl), VP8 alone, into the build folder. On x86-64 with nasm or yasm at hand its own SIMD code; else its plain C
# (generic-gnu), which needs no assembler.
find_program(RG_MAKE NAMES gmake make REQUIRED)
cmake_host_system_information(RESULT rg_cores QUERY NUMBER_OF_LOGICAL_CORES)
math(EXPR rg_vpx_jobs "(${rg_cores} + 1) / 2")  # at most half the cores (CLAUDE.md)
set(rg_vpx_prefix ${CMAKE_BINARY_DIR}/libvpx)
set(rg_vpx_lib ${rg_vpx_prefix}/lib/libvpx.a)
set(rg_vpx_target generic-gnu)
if(NOT APPLE AND CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
  find_program(RG_VPX_ASM NAMES nasm yasm)
  if(RG_VPX_ASM)
    set(rg_vpx_target x86_64-linux-gcc)
  endif()
endif()
set(rg_vpx_cflags "-O2 -fPIC")
if(APPLE)
  if(CMAKE_OSX_DEPLOYMENT_TARGET)
    string(APPEND rg_vpx_cflags " -mmacosx-version-min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
  endif()
  if(CMAKE_OSX_ARCHITECTURES)
    string(APPEND rg_vpx_cflags " -arch ${CMAKE_OSX_ARCHITECTURES}")
  endif()
  if(CMAKE_OSX_SYSROOT)
    string(APPEND rg_vpx_cflags " -isysroot ${CMAKE_OSX_SYSROOT}")
  endif()
endif()
ExternalProject_Add(rg-libvpx-build
  URL https://codeload.github.com/webmproject/libvpx/tar.gz/6df3ec34557879fff673706f4a1d9fbd0f3a6f0e
  URL_HASH SHA256=073bd6202e4c55c8cb759abbb123aecd4cc8d99f52ba27af790178cfb1108423
  DOWNLOAD_NAME libvpx-1.17.0.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  PREFIX ${rg_vpx_prefix}
  INSTALL_DIR ${rg_vpx_prefix}
  # LD too: libvpx's configure links with plain `gcc` otherwise, which a system with gcc-12 alone does not have.
  CONFIGURE_COMMAND ${CMAKE_COMMAND} -E env CC=${CMAKE_C_COMPILER} CXX=${CMAKE_CXX_COMPILER} AR=${CMAKE_AR}
                    LD=${CMAKE_C_COMPILER}
                    <SOURCE_DIR>/configure --target=${rg_vpx_target} --prefix=<INSTALL_DIR> --libdir=<INSTALL_DIR>/lib
                    --disable-vp9 --disable-examples --disable-tools --disable-docs --disable-unit-tests
                    --disable-webm-io --disable-libyuv --disable-multithread --enable-pic --enable-static
                    --disable-shared "--extra-cflags=${rg_vpx_cflags}"
  BUILD_COMMAND ${RG_MAKE} -j${rg_vpx_jobs}
  INSTALL_COMMAND ${RG_MAKE} install
  BUILD_BYPRODUCTS ${rg_vpx_lib}
  LOG_CONFIGURE TRUE
  LOG_BUILD TRUE
  LOG_INSTALL TRUE
  LOG_OUTPUT_ON_FAILURE TRUE
)
file(MAKE_DIRECTORY ${rg_vpx_prefix}/include)
add_library(rg-vpx STATIC IMPORTED GLOBAL)
set_target_properties(rg-vpx PROPERTIES IMPORTED_LOCATION ${rg_vpx_lib}
                                        INTERFACE_INCLUDE_DIRECTORIES ${rg_vpx_prefix}/include)
if(NOT APPLE)
  set_target_properties(rg-vpx PROPERTIES INTERFACE_LINK_LIBRARIES m)
endif()
add_dependencies(rg-vpx rg-libvpx-build)
