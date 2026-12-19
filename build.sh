#!/data/data/com.termux/files/usr/bin/bash
set -e
cd "$(dirname "$0")"
CXX=${CXX:-clang++}
$CXX -O2 -std=c++17 -Isrc -Ithird_party src/gltf_loader.cpp src/inspect.cpp -o bmod_inspect
echo "ok: ./bmod_inspect"
