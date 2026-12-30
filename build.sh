#!/bin/sh
# Cross-builds build/DroneLock.asi and build/tests.exe with Zig (clang). This is how the release was built.
# Usage: ZIG=/path/to/zig ./build.sh
set -e
cd "$(dirname "$0")"
ZIG="${ZIG:-zig}"
mkdir -p build/inc
echo '#include <xinput.h>' > build/inc/Xinput.h
FLAGS="-target x86_64-windows-gnu -std=c++17 -O2 -fms-extensions -D_CRT_SECURE_NO_WARNINGS -DNOMINMAX -fno-sanitize=all -UNDEBUG -w -Isdk -Isrc -Ibuild/inc"
LIBS="-luser32 -lpsapi -lxinput9_1_0"
"$ZIG" c++ $FLAGS tests/tests.cpp src/stub.S -o build/tests.exe $LIBS
"$ZIG" c++ $FLAGS -shared -s src/DroneLock.cpp src/stub.S -o build/DroneLock.dll $LIBS
mv build/DroneLock.dll build/DroneLock.asi
echo "built build/DroneLock.asi and build/tests.exe"
