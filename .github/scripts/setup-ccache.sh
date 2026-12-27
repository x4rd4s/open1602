#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Installs ccache on a runner of the CI and has CMake compile through it in the steps that follow.
# The cache lies in .ccache of the checkout, which ci.yml restores and keeps.
set -euo pipefail

case "$RUNNER_OS" in
  Linux) .github/scripts/apt-install.sh ccache ;;
  macOS) brew install ccache ;;
  Windows)
    # By its checksum, as the sources of fetch-source.sh by their commit.
    name=ccache-4.14.2-windows-x86_64
    curl -sSfL --retry 3 -o "$RUNNER_TEMP/ccache.zip" \
      "https://github.com/ccache/ccache/releases/download/v4.14.2/$name.zip"
    echo "6993ce645e53192cec592ee23186200b574ac4c59097ecde8d9cfd681b47ae84 *$RUNNER_TEMP/ccache.zip" | sha256sum -c -
    cmake -E chdir "$RUNNER_TEMP" cmake -E tar xf ccache.zip # there is no unzip
    cygpath -w "$RUNNER_TEMP/$name" >> "$GITHUB_PATH"
    ;;
esac

{
  echo "CCACHE_DIR=$GITHUB_WORKSPACE/.ccache"
  echo "CCACHE_BASEDIR=$GITHUB_WORKSPACE"
  echo "CCACHE_COMPILERCHECK=content" # an image with another compiler of the same date starts anew
  echo "CCACHE_MAXSIZE=600M"
  echo "CMAKE_C_COMPILER_LAUNCHER=ccache"
  echo "CMAKE_CXX_COMPILER_LAUNCHER=ccache"
} >> "$GITHUB_ENV"
