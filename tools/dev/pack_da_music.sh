#!/bin/bash
set -eu
D=${1:-/work2/tanyunlong/dylan/AC8215_DA}
O=${2:-/tmp/da_music}
BK=${BK:-/work2/tanyunlong/dylan}
[ -d "$D/source" ] && [ -d "$D/buildroot" ] || { echo "not a DA tree: $D"; exit 1; }
rm -rf "$O" "$O.tgz"; mkdir -p "$O/tree" "$O/app"
cd "$D"
C=source/vendor/autochips/proprietary/build/configs
MP=source/packages/application/musicplayer
APP=source/vendor/hcn/application

{
  printf '%s\n' "$C/Config.in" "$C/configs/ac83xx_defconfig" \
    "$C/package/alsa-plugins/alsa-plugins.mk" \
    "$C/package/application/musicplayer/Config.in" "$C/package/application/musicplayer/musicplayer.mk" \
    "$C/package/hcn_application/hcn_application.mk" "$C/package/lib_mw/lib_mw.mk" \
    prebuild/atc_ftl/atc_lib.a
  find "$MP" -type f ! -name '*.o' ! -name '*.a' ! -name '*.so' ! -name '*.so.*' ! -name '*.d' \
       ! -name '*.orig*' ! -path '*/build/*' ! -name musicplayer_test ! -name music_app_cli
} | LC_ALL=C sort > "$O/files.txt"
find "$MP" -type f \( -name '*.o' -o -name '*.a' -o -name '*.so' -o -name '*.so.*' -o -name '*.d' -o -path '*/build/*' \
     -o -name musicplayer_test -o -name music_app_cli \) | LC_ALL=C sort > "$O/skipped_musicplayer_artifacts.txt"
while read -r f; do [ -f "$f" ] || { echo "MISSING $f"; exit 1; }; done < "$O/files.txt"
tar -cf - -T "$O/files.txt" | tar -C "$O/tree" -xpf -

git -C "$APP" rev-parse HEAD > "$O/app/HEAD"
git -C "$APP" diff HEAD > "$O/app/modified.patch"
git -C "$APP" diff --name-only --diff-filter=d HEAD > "$O/app/modified.txt"
git -C "$APP" diff --name-only --diff-filter=D HEAD > "$O/app/deleted.txt"
git -C "$APP" ls-files --others --exclude-standard > "$O/app/untracked.txt"
mkdir -p "$O/app/files"
(cd "$APP" && cat "$O/app/modified.txt" "$O/app/untracked.txt" | tar -cf - -T - ) | tar -C "$O/app/files" -xpf -

VER=$(sed -n 's/^FFMPEG_VERSION = //p' buildroot/package/ffmpeg/ffmpeg.mk)
WANT=$(awk '$1=="sha256" && $3=="ffmpeg-'"$VER"'.tar.xz"{print $2}' buildroot/package/ffmpeg/ffmpeg.hash)
TB=""; for c in buildroot/dl/ffmpeg buildroot/dl dl/ffmpeg dl; do [ -f "$c/ffmpeg-$VER.tar.xz" ] && { TB="$c/ffmpeg-$VER.tar.xz"; break; }; done
[ -n "$TB" ] && [ "$(sha256sum "$TB" | cut -d' ' -f1)" = "$WANT" ] || { echo "ffmpeg tarball missing or sha256 mismatch"; exit 1; }
mkdir -p "$O/tree/buildroot/dl/ffmpeg"; cp -p "$TB" "$O/tree/buildroot/dl/ffmpeg/"

{
  echo "== kernel/build files changed after the DA delivery, compared with the backups in $BK"
  for p in "source/kernel/kernel-3.18/drivers/misc/atc/bootanimation/bootanidrv.c:bootanidrv.c.orig" \
           "source/kernel/kernel-3.18/drivers/misc/atc/metazone/ac83xx/metazone_drv/metazone_drv.c:metazone_drv.c.orig" \
           "source/kernel/kernel-3.18/drivers/video/fbdev/atc/ac83xx/displayinit.c:displayinit.c.orig" \
           "source/kernel/kernel-3.18/arch/arm/configs/ac83xx_defconfig:ac83xx_kernel_defconfig.orig" \
           "source/kernel/kernel-3.18/drivers/net/wireless/aic/aic8800/Kconfig:aic8800_Kconfig.orig"; do
    f=${p%%:*}; b=$BK/${p##*:}
    if [ ! -f "$b" ]; then r="no backup"; elif cmp -s "$f" "$b"; then r="same as backup"; else r="DIFFERS from backup"; fi
    printf '%-26s %s  %s\n' "$r" "$(stat -c %y "$f" | cut -c1-16)" "$f"
  done
  for f in source/kernel/kernel-3.18/include/linux/mmc/atc_storage_partition.h build/setup build/tools/ATCUpgradeTool/config.ini; do
    printf '%-26s %s  %s\n' "no backup" "$(stat -c %y "$f" | cut -c1-16)" "$f"
  done
  echo "== atc_lib.a"; md5sum prebuild/atc_ftl/atc_lib.a; ls -l "$BK"/atc_lib.a.DA_orig 2>/dev/null && md5sum "$BK"/atc_lib.a.DA_orig
} > "$O/CHECK.txt"

(cd "$O" && find tree app -type f -exec md5sum {} + | LC_ALL=C sort -k2 > MD5SUMS)
tar -C "$(dirname "$O")" -czf "$O.tgz" "$(basename "$O")"
echo "files: $(wc -l < "$O/files.txt")  skipped artifacts: $(wc -l < "$O/skipped_musicplayer_artifacts.txt")  app: $(wc -l < "$O/app/modified.txt") modified, $(wc -l < "$O/app/deleted.txt") deleted, $(wc -l < "$O/app/untracked.txt") untracked"
cat "$O/CHECK.txt"
ls -l "$O.tgz"; md5sum "$O.tgz"
