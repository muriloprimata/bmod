#!/data/data/com.termux/files/usr/bin/bash
set -e
cd "$(dirname "$0")/.."
mkdir -p third_party
get() {
  curl -fsSL -o "third_party/$1" "$2"
  [ "$(wc -c < "third_party/$1")" -gt 10000 ] || { echo "falhou: $1"; exit 1; }
  echo "ok: $1"
}
get cgltf.h     https://raw.githubusercontent.com/jkuhlmann/cgltf/master/cgltf.h
get stb_image.h https://raw.githubusercontent.com/nothings/stb/master/stb_image.h
