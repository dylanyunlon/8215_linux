#!/bin/bash
set -e
TREE=${1:?usage: $0 <tree>}
CFG=$TREE/source/vendor/autochips/proprietary/build/configs/package
MPMK=$CFG/application/musicplayer/musicplayer.mk
MWMK=$CFG/lib_mw/lib_mw.mk
[ -f "$MPMK" ] || { echo "missing: $MPMK"; exit 1; }
[ -f "$MWMK" ] || { echo "missing: $MWMK"; exit 1; }
[ -f "$TREE/source/vendor/hcn/middleware/module/music/hcn_music_mw.c" ] || { echo "missing: middleware/module/music/hcn_music_mw.c (deploy first)"; exit 1; }

python3 - "$MPMK" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
if 'libhcn_music.so' not in s:
    print('[musicplayer.mk] no libhcn_music.so steps present: nothing to remove')
    sys.exit(0)
build = (
    '\t@echo "Building libhcn_music.so ..."\n'
    '\t$(TARGET_MAKE_ENV) $(MAKE) -C $(@D)/hcn_music \\\n'
    '\t\tCC="$(TARGET_CC)" NM="$(TARGET_NM)" \\\n'
    '\t\tTOPDIR=$(TOPDIR)/.. \\\n'
    '\t\tMP_LIBDIR=$(@D) \\\n'
    '\t\tEXTRA_LDFLAGS="-L$(STAGING_DIR)/usr/lib -Wl,-rpath-link,$(STAGING_DIR)/usr/lib" \\\n'
    '\t\tcheck\n'
)
staging = (
    '\t$(INSTALL) -m 0755 -D $(@D)/hcn_music/libhcn_music.so $(STAGING_DIR)/usr/lib/libhcn_music.so\n'
    '\t$(INSTALL) -m 0644 -D $(@D)/hcn_music/include/hcn_music.h $(STAGING_DIR)/usr/include/mw/hcn_music.h\n'
)
target = '\t$(INSTALL) -m 0755 -D $(STAGING_DIR)/usr/lib/libhcn_music.so $(TARGET_DIR)/usr/lib/libhcn_music.so\n'
for blk in (build, staging, target):
    if blk not in s:
        sys.exit('[musicplayer.mk] expected block not found verbatim; restore musicplayer.mk.orig by hand')
    s = s.replace(blk, '')
open(p, 'w').write(s)
print('[musicplayer.mk] libhcn_music.so build and install steps removed')
PY

python3 - "$MWMK" <<'PY'
import os, sys
p = sys.argv[1]
s = open(p).read()
if 'hcn_music_mw.h' in s:
    print('[lib_mw.mk] already patched')
    sys.exit(0)
if not os.path.exists(p + '.orig'):
    open(p + '.orig', 'w').write(s)
def sub(old, new):
    global s
    if old not in s:
        sys.exit('[lib_mw.mk] expected text not found: %r' % old[:60])
    s = s.replace(old, new, 1)
sub('LIB_MW_DEPENDENCIES = directrender\n', 'LIB_MW_DEPENDENCIES = directrender musicplayer\n')
sub('LIB_MW_PUBLIC_HEADERS += hal/include/hal_music.h\n', '')
sub('LIB_MW_PUBLIC_HEADERS += module/music/music_mw.h\n', 'LIB_MW_PUBLIC_HEADERS += module/music/hcn_music_mw.h\n')
sub('\t\tDIRECTRENDER_INC="$(STAGING_DIR)/usr/include" -C $(@D)\n',
    '\t\tDIRECTRENDER_INC="$(STAGING_DIR)/usr/include" \\\n\t\tEXTRA_INCFLAGS="-I$(STAGING_DIR)/usr/include" -C $(@D)\n')
lines = s.split('\n')
lines = [l for l in lines if 'libhcn_music_hal.so' not in l]
s = '\n'.join(lines)
open(p, 'w').write(s)
print('[lib_mw.mk] patched: musicplayer dependency, hcn_music_mw.h public header, EXTRA_INCFLAGS, hal .so installs removed')
PY

echo
echo "next (reconfigure is required, -rebuild alone will not rerun cmake configure):"
echo "  rm -rf $TREE/out/build/ac83xx/lib_mw* $TREE/out/build/ac83xx/musicplayer* $TREE/out/build/ac83xx/hcn_application*"
echo "  ./allmake.sh -a <same args as before>"
