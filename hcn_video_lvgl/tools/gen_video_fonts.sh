#!/bin/sh
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
TTC=${1:-/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc}
OUT=${2:-$HERE/../lvgl/lvgl_app/fonts}
SRC=${3:-$HERE/../lvgl/lvgl_app/screens/ui_Video.c}
SIZES=${VIDEO_FONT_SIZES:-"20:4 32:4"}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

python3 - "$TTC" "$SRC" "$TMP" <<'PY'
import re, sys
from fontTools.ttLib import TTCollection
ttc, src, tmp = sys.argv[1], sys.argv[2], sys.argv[3]
for f in TTCollection(ttc).fonts:
    fam = f['name'].getDebugName(1) or ''
    if fam.endswith('SC'):
        f.save(tmp + '/cjk_sc.otf')
        print('face:', fam)
        break
else:
    sys.exit('no SC face in ' + ttc)
text = open(src, encoding='utf-8').read()
literals = re.findall(r'"((?:[^"\\\n]|\\.)*)"', text)
chars = sorted({c for lit in literals for c in lit if ord(c) > 0x7E})
open(tmp + '/symbols.txt', 'w', encoding='utf-8').write(''.join(chars))
print('characters:', len(chars))
PY

mkdir -p "$OUT"
for SB in $SIZES; do
    S=${SB%%:*}
    BPP=${SB##*:}
    npx --yes lv_font_conv --font "$TMP/cjk_sc.otf" --size "$S" --bpp "$BPP" --no-compress \
        -r 0x20-0x7E --symbols "$(cat "$TMP/symbols.txt")" \
        --format lvgl --lv-include lvgl.h --lv-font-name "video_font_$S" \
        -o "$OUT/video_font_$S.c"
    ls -l "$OUT/video_font_$S.c" | awk '{printf "video_font_%s.c  %.0f KB\n", "'"$S"'", $5/1024}'
done
