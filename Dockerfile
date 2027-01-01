# SPDX-License-Identifier: GPL-3.0-or-later
#
# The toolchain of CI's Linux jobs (.github/workflows/ci.yml) as an image, for IDEs and for building
# on any distribution: GCC 13, Clang 18 with clang-format and clang-tidy, CMake, Ninja, GDB, gcovr
# and SDL 3. It holds tools only, neither Open1602's sources nor game data; the source folder is
# mounted. How to use it: docs/install.md, "Toolchain in a container".
#
#   docker build -t open1602-toolchain .
FROM ubuntu:24.04 AS tools

ENV LANG=C.UTF-8

# clang, clang-format and clang-tidy are version 18 in Ubuntu 24.04; their packages bring the names
# with and without the version. llvm has the symbolizer of the sanitizers' reports. The libraries
# from libegl1-mesa-dev on are zlib and what SDL is built with.
RUN --mount=type=bind,source=.github/scripts,target=/tmp/scripts \
    export DEBIAN_FRONTEND=noninteractive \
    && echo 'APT::Install-Recommends "false";' > /etc/apt/apt.conf.d/90no-recommends \
    && /tmp/scripts/apt-install.sh \
        ca-certificates \
        ccache \
        clang \
        clang-format \
        clang-tidy \
        cmake \
        g++ \
        gcc \
        gdb \
        git \
        libclang-rt-18-dev \
        llvm \
        ninja-build \
        pipx \
        pkg-config \
        python3 \
        libegl1-mesa-dev \
        libgl1-mesa-dev \
        libwayland-dev \
        libx11-dev \
        libxcursor-dev \
        libxext-dev \
        libxi-dev \
        libxkbcommon-dev \
        libxrandr-dev \
        libxss-dev \
        wayland-protocols \
        zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

# Ubuntu 24.04 has no SDL 3 package. Built in a stage of its own: only what it installs goes into
# the image.
FROM tools AS sdl
# As in ci.yml. fetch-source.sh knows the commit of this version only.
ARG SDL_VERSION=3.2.24
RUN --mount=type=bind,source=.github/scripts,target=/tmp/scripts \
    /tmp/scripts/fetch-source.sh SDL "$SDL_VERSION" /tmp/sdl-src \
    && cmake -S /tmp/sdl-src -B /tmp/sdl-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DCMAKE_INSTALL_PREFIX=/usr/local \
    && cmake --build /tmp/sdl-build \
    && DESTDIR=/tmp/sdl-install cmake --install /tmp/sdl-build

FROM tools
ARG GCOVR_VERSION=8.3
RUN PIPX_HOME=/opt/pipx PIPX_BIN_DIR=/usr/local/bin pipx install "gcovr==$GCOVR_VERSION"

# In /usr/local CMake finds it without CMAKE_PREFIX_PATH.
COPY --from=sdl /tmp/sdl-install/usr/local/ /usr/local/
RUN ldconfig
