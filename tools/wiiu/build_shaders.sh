#!/bin/sh
# Assembles the GX2 shaders of the Wii U renderer (src/render/gx2/shaders)
# with decaf-emu's latte-assembler and regenerates dsgx_gsh.h.
#
#   tools/wiiu/build_shaders.sh /path/to/latte-assembler
#
# latte-assembler: https://github.com/decaf-emu/decaf-emu (tools/latte-assembler).
# tools/wiiu/build_latte_assembler.sh builds it on Linux without the rest of decaf.
set -e
LA=${1:-latte-assembler}
cd "$(dirname "$0")/../../src/render/gx2/shaders"
"$LA" assemble --vsh=dsgx.vsh --psh=dsgx.psh dsgx.gsh
python3 - <<'PY'
d = open('dsgx.gsh', 'rb').read()
rows = ['\t' + ', '.join('0x%02x' % b for b in d[i:i + 16]) + ',' for i in range(0, len(d), 16)]
open('dsgx_gsh.h', 'w').write(
    "#pragma once\n"
    "// Generated from dsgx.vsh + dsgx.psh by tools/wiiu/build_shaders.sh\n"
    "// (decaf-emu latte-assembler). Do not edit: change the .vsh/.psh and rerun.\n"
    "#include <stdint.h>\n"
    "alignas(256) static const uint8_t k_dsgxGsh[%d] = {\n%s\n};\n" % (len(d), '\n'.join(rows)))
PY
echo "dsgx.gsh: $(wc -c < dsgx.gsh) bytes"
