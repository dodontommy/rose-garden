# The Linux build's container (packaging/linux/build.py): Ubuntu 22.04, so the program needs no glibc newer than
# 2.35 and runs on a stock Ubuntu 22.04 and on a Steam Deck (SteamOS 3). It holds the compilers, CMake and Ninja, and
# the headers SDL needs to build its back ends (X11, Wayland, PipeWire, PulseAudio, ALSA...), which SDL itself loads
# at run time from the player's system: the program links none of them. perl and nasm build libvpx (the free clip
# encoder, app/clip_free.cmake): its configure script needs perl, its x86-64 SIMD code nasm. Nothing of a ROM set is
# ever in it.
# The base image by digest (ubuntu:22.04's index on 2026-12-23), so this PC and the release and CI workflows build on
# the same one.
FROM ubuntu:22.04@sha256:f8094bc50f643efc04935a4bc01e4050c7e117cfaefc6653c8215aa876f7762f

ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
      ca-certificates python3-pip pkg-config ninja-build make binutils file perl nasm \
      gcc-12 g++-12 clang-15 \
      libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev \
      libxkbcommon-dev libwayland-dev wayland-protocols libdecor-0-dev \
      libegl-dev libgl-dev libgles-dev libdrm-dev libgbm-dev \
      libpulse-dev libasound2-dev libpipewire-0.3-dev libjack-jackd2-dev \
      libdbus-1-dev libudev-dev libibus-1.0-dev libusb-1.0-0-dev \
      libcurl3-gnutls \
    && rm -rf /var/lib/apt/lists/*
# Ubuntu 22.04's CMake is 3.22; the tree needs 3.25 or newer.
RUN pip3 install --no-cache-dir cmake==3.31.6
