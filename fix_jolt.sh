#!/data/data/com.termux/files/usr/bin/bash
cd ~/bmodxd || exit 1
CM=CMakeLists.txt
PH=$(grep -rl "RegisterTypes" src | head -n 1)
echo "arquivo da fisica: $PH"
[ -z "$PH" ] && { echo "nao achei nenhum arquivo com RegisterTypes em src/"; exit 1; }

# 0) religa o que foi comentado nos testes (se estiver com //)
sed -i -E 's#^([[:space:]]*)//[[:space:]]*(RegisterDefaultAllocator\(\);)#\1\2#' "$PH"
sed -i -E 's#^([[:space:]]*)//[[:space:]]*(RegisterTypes\(\);)#\1\2#' "$PH"
sed -i -E 's#^([[:space:]]*)//[[:space:]]*(m_impl->system\.(Init|Update)\()#\1\2#' "$PH"

# 1) Jolt com runtime dinamico (antes do FetchContent_MakeAvailable)
if ! grep -q "USE_STATIC_MSVC_RUNTIME_LIBRARY" "$CM"; then
  sed -i '0,/FetchContent_MakeAvailable/s//set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)\n&/' "$CM"
fi

# 2) include do Factory
grep -q "Core/Factory.h" "$PH" || sed -i '0,/#include <Jolt\/Jolt.h>/s//&\n#include <Jolt\/Core\/Factory.h>/' "$PH"

# 3) cria o Factory logo antes do RegisterTypes()
grep -q "Factory::sInstance" "$PH" || sed -i '0,/^\([[:space:]]*\)RegisterTypes();/s//\1Factory::sInstance = new Factory();\n\1RegisterTypes();/' "$PH"

echo; echo "--- CMake ---"
grep -n -B1 -A1 "USE_STATIC_MSVC_RUNTIME_LIBRARY" "$CM"
echo; echo "--- $PH ---"
grep -n -E "Jolt.h|Factory|RegisterDefaultAllocator|RegisterTypes|system\.(Init|Update)|#if 0|#endif" "$PH"
echo; git --no-pager diff --stat
