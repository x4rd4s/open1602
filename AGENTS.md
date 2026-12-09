# Notes for agents

## Local Windows build (llvm-mingw)

After every build, copy the three DLLs the binaries need into the build's `bin/` folder, or
`open1602.exe`, `o1602-tool.exe` and the tests fail to start (exit code `0xc0000135`):

- `C:/tmp/open1602-toolchain/llvm-mingw-20261202-ucrt-x86_64/x86_64-w64-mingw32/bin/libc++.dll`
- `C:/tmp/open1602-toolchain/llvm-mingw-20261202-ucrt-x86_64/x86_64-w64-mingw32/bin/libunwind.dll`
- `C:/tmp/open1602-release-deps/zlib/bin/libzlib.dll`
