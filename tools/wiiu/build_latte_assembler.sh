#!/bin/sh
# Builds decaf-emu's latte-assembler alone (no emulator, no Qt/Vulkan/SDL).
#   tools/wiiu/build_latte_assembler.sh [workdir]   -> <workdir>/b/latte-assembler
set -e
W=${1:-/tmp/latte-assembler}
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$W"
[ -d "$W/decaf-emu" ] || git clone --depth 1 https://github.com/decaf-emu/decaf-emu "$W/decaf-emu"
cd "$W/decaf-emu"
for m in excmd cpp-peglib fmt glslang spdlog gsl-lite addrlib cnl; do
	git submodule update --init --depth 1 "libraries/$m"
done
# decaf-emu bug: the parser gets comment tokens without the leading ';', so
# its regex never matched and every '; $REGISTER = value' line of a shader
# was silently ignored (shaders without inputs/outputs: black screen on the
# console). Make the ';' optional.
sed -i 's/";\[\[:space:\]\]\*\\\\\$/";?[[:space:]]*\\\\$/' tools/latte-assembler/src/gfd.cpp
grep -q '";?\[\[:space:\]\]' tools/latte-assembler/src/gfd.cpp || { echo "regex patch failed"; exit 1; }
cd "$W"
sed "s|^set(D .*)|set(D $W/decaf-emu)|" "$HERE/latte-assembler.CMakeLists.txt" > CMakeLists.txt
cmake -S . -B b -DCMAKE_BUILD_TYPE=Release
cmake --build b --target latte-assembler -j"$(nproc)"
echo "$W/b/latte-assembler"
