#!/bin/bash
set -e
TREE=${1:?usage: $0 <tree>}
CFG=$TREE/source/vendor/autochips/proprietary/build/configs/package
MK=$CFG/application/musicplayer/musicplayer.mk
APPMK=$CFG/hcn_application/hcn_application.mk

[ -f "$MK" ] || { echo "missing: $MK"; exit 1; }
[ -f "$TREE/source/packages/application/musicplayer/hcn_music/Makefile" ] || { echo "missing: source/packages/application/musicplayer/hcn_music/Makefile (deploy the hcn_music directory first)"; exit 1; }

python3 - "$MK" <<'PY'
import os, re, sys
p = sys.argv[1]
s = open(p).read()
if 'libhcn_music.so' in s:
    print('[mk] musicplayer.mk already builds libhcn_music.so')
    sys.exit(0)
if not os.path.exists(p + '.orig'):
    open(p + '.orig', 'w').write(s)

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
target = (
    '\t$(INSTALL) -m 0755 -D $(STAGING_DIR)/usr/lib/libhcn_music.so $(TARGET_DIR)/usr/lib/libhcn_music.so\n'
)

def add(name, text):
    global s
    m = re.search(r'(define %s\n)(.*?)(\nendef)' % re.escape(name), s, re.S)
    if not m:
        sys.exit('[mk] block not found: define %s' % name)
    body = m.group(2)
    if not body.endswith('\n'):
        body += '\n'
    s = s[:m.start()] + m.group(1) + body + text.rstrip('\n') + m.group(3) + s[m.end():]

add('MUSICPLAYER_BUILD_CMDS', build)
add('MUSICPLAYER_INSTALL_STAGING_CMDS', staging)
add('MUSICPLAYER_INSTALL_TARGET_CMDS', target)
open(p, 'w').write(s)
print('[mk] musicplayer.mk patched: libhcn_music.so build + staging + target install')
PY

if [ -f "$APPMK" ]; then
    if grep -Eq '^HCN_APPLICATION_DEPENDENCIES.*\bmusicplayer\b' "$APPMK" && grep -q 'HCN_APP_MUSIC_SRC' "$APPMK"; then
        echo "[mk] hcn_application.mk already depends on musicplayer and passes HCN_APP_MUSIC_SRC: nothing to change"
    else
        echo "[mk] WARNING: hcn_application.mk lacks the musicplayer dependency or -DHCN_APP_MUSIC_SRC; run enable_music_in_hcn_application.sh first"
    fi
else
    echo "[mk] note: $APPMK not found"
fi

echo
echo "next (reconfigure is required, -rebuild alone will not rerun cmake configure):"
echo "  rm -rf $TREE/out/build/ac83xx/musicplayer* $TREE/out/build/ac83xx/hcn_application*"
echo "  ./allmake.sh -a <same args as before>"
echo "to fall back to the static backend add to hcn_app_config.cmake: set(HCN_APP_CFG_MUSIC_BACKEND STATIC)"
