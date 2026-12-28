#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Fetches the sources of a library the workflows build themselves, by its commit: a tag moved in the
# library's repository cannot change what a release holds. A new version needs its commit here
# (git ls-remote <repository> 'refs/tags/<tag>*'; of an annotated tag the line with ^{}).
#
#   fetch-source.sh SDL|zlib <version> <folder>
set -euo pipefail

case "$1 $2" in
  'SDL 3.2.24') repository=libsdl-org/SDL commit=a8589a84226a6202831a3d49ff4edda4acab9acd ;;
  'zlib 1.3.1') repository=madler/zlib commit=51b7f2abdade71cd9bb0e7a373ef2610ec6f9daf ;;
  *)
    echo "::error::no commit known for $1 $2 (.github/scripts/fetch-source.sh)" >&2
    exit 1 ;;
esac

git init -q "$3"
git -C "$3" fetch -q --depth 1 "https://github.com/$repository" "$commit"
git -C "$3" checkout -q FETCH_HEAD
