#!/bin/bash
set -eu
REPO=$(cd "$(dirname "$0")/../.." && pwd)
MAN=$REPO/tools/dev/da_music_manifest.tsv
T=${1:?usage: $0 <DA tree> [--apply]}
APPLY=${2:-}
[ -d "$T/source" ] && [ -d "$T/buildroot" ] || { echo "not a DA tree: $T"; exit 1; }
new=0; upd=0; same=0; bad=0; LIST=$(mktemp)
while IFS=$'\t' read -r src dst acc; do
  s=$REPO/$src; d=$T/$dst
  [ -f "$s" ] || { echo "MISSING IN REPO  $src"; bad=$((bad+1)); continue; }
  ms=$(md5sum < "$s" | cut -c1-32)
  if [ ! -e "$d" ]; then
    if [ "$acc" = "*" ]; then new=$((new+1)); echo "$src	$dst" >> "$LIST"
    else echo "ABSENT (expected original)  $dst"; bad=$((bad+1)); fi
    continue
  fi
  md=$(md5sum < "$d" | cut -c1-32)
  if [ "$md" = "$ms" ]; then same=$((same+1)); continue; fi
  if [ "$acc" = "*" ] || [[ ",$acc," == *",$md,"* ]]; then upd=$((upd+1)); echo "$src	$dst" >> "$LIST"
  else echo "CONFLICT  $dst  (md5 $md is neither the original DA file nor ours)"; bad=$((bad+1)); fi
done < "$MAN"
echo "new: $new  update: $upd  already up to date: $same  conflict/missing: $bad"
[ "$bad" -eq 0 ] || { rm -f "$LIST"; echo "nothing changed"; exit 1; }
[ "$APPLY" = "--apply" ] || { rm -f "$LIST"; echo "dry run; add --apply to copy"; exit 0; }
[ -s "$LIST" ] || { rm -f "$LIST"; echo "nothing to do"; exit 0; }
BK=$(dirname "$T")/backup_da_music_$(date +%m%d_%H%M%S).tgz
( cd "$T" && cut -f2 "$LIST" | while read -r f; do [ -e "$f" ] && echo "$f"; done | tar -czf "$BK" -T - ) && echo "backup: $BK"
while IFS=$'\t' read -r src dst; do
  mkdir -p "$(dirname "$T/$dst")"; cp "$REPO/$src" "$T/$dst"
  [ "$(md5sum < "$REPO/$src")" = "$(md5sum < "$T/$dst")" ] || { echo "VERIFY FAILED $dst"; exit 1; }
done < "$LIST"
echo "copied $(wc -l < "$LIST") files, all md5 verified"
rm -f "$LIST"
echo "next: rm -rf $T/out/build/ac83xx/{musicplayer,lib_mw,hcn_application,alsa-plugins}* && cd $T && ./allmake.sh -a nand-256-ddr-256 -d userdebug -m false"
