#!/bin/sh
f="$1"
[ -n "$f" ] && [ -f "$f" ] || exit 0
if grep -q '^Change-Id: I[0-9a-f]\{40\}$' "$f"; then
    exit 0
fi
id="I$( { git var GIT_COMMITTER_IDENT; git rev-parse -q --verify HEAD 2>/dev/null; cat "$f"; date +%s%N; } | git hash-object --stdin )"
sed -i -e :a -e '/^\n*$/{$d;N;ba' -e '}' "$f"
printf '\nChange-Id: %s\n' "$id" >> "$f"
