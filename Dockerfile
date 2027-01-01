# SPDX-License-Identifier: GPL-3.0-or-later
#
# The toolchain of CI's Linux jobs (.github/workflows/ci.yml) as an image, for IDEs and for building
# on any distribution: GCC 13, Clang 18 with clang-format and clang-tidy, CMake, Ninja, GDB, gcovr
# and SDL 3. It holds tools only, neither Open1602's sources nor game data; the source folder is
# mounted. How to use it: docs/install.md, "Toolchain in a container".
#
#   docker build -t open1602-toolchain .
FROM ubuntu:24.04

# As in ci.yml. fetch-source.sh knows the commit of this version only.
ARG SDL_VERSION=3.2.24
ARG GCOVR_VERSION=8.3

ENV LANG=C.UTF-8

COPY .github/scripts/apt-install.sh .github/scripts/fetch-source.sh /tmp/scripts/

# clang, clang-format and clang-tidy are version 18 in Ubuntu 24.04; their packages bring the names
# with and without the version. llvm has the symbolizer of the sanitizers' reports.
RUN export DEBIAN_FRONTEND=noninteractive \
    && echo 'APT::Install-Recommends "false";' > /etc/apt/apt.conf.d/90no-recommends \
    && /tmp/scripts/apt-install.sh ca-certificates git gcc g++ gdb clang clang-format clang-tidy \
        libclang-rt-18-dev llvm cmake ninja-build ccache pkg-config python3 pipx zlib1g-dev \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libwayland-dev \
        libxkbcommon-dev wayland-protocols libegl1-mesa-dev libgl1-mesa-dev \
    && rm -rf /var/lib/apt/lists/*

RUN PIPX_HOME=/opt/pipx PIPX_BIN_DIR=/usr/local/bin pipx install "gcovr==$GCOVR_VERSION"

# Ubuntu 24.04 has no SDL 3 package. In /usr/local CMake finds it without CMAKE_PREFIX_PATH.
RUN /tmp/scripts/fetch-source.sh SDL "$SDL_VERSION" /tmp/sdl-src \
    && cmake -S /tmp/sdl-src -B /tmp/sdl-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF \
    && cmake --build /tmp/sdl-build \
    && cmake --install /tmp/sdl-build \
    && ldconfig \
    && rm -rf /tmp/sdl-src /tmp/sdl-build /tmp/scripts
