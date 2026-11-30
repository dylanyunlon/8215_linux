#!/bin/bash
set -euo pipefail

ALIAS=${ALIAS:-c126}
PORT=${PORT:-17422}
LOGIN=${LOGIN:-tanyunlong}
PERSIST=${PERSIST:-8h}
CFG=${SSH_CONFIG:-$HOME/.ssh/config}
CONNECT=0

usage() {
    echo "usage: $0 [--connect]"
    echo "  writes one idempotent 'Host $ALIAS' block into $CFG (existing blocks of that name are replaced)"
    echo "  --connect  also run 'ssh $ALIAS hostname' once (asks for the password, then connection is reused)"
    echo "  env: ALIAS PORT LOGIN PERSIST SSH_CONFIG"
    exit 2
}

for a in "$@"; do
    case $a in
        --connect) CONNECT=1 ;;
        *) usage ;;
    esac
done

if ! [[ $PERSIST =~ ^(yes|no|[0-9]{1,5}[smhdw]?)$ ]]; then
    echo "bad PERSIST '$PERSIST' (use yes, no, or a short time like 30m, 8h, 1d)"
    exit 1
fi
if ! [[ $PORT =~ ^[0-9]{1,5}$ ]] || [ "$PORT" -lt 1 ] || [ "$PORT" -gt 65535 ]; then
    echo "bad PORT '$PORT'"
    exit 1
fi

mkdir -p "$(dirname "$CFG")"
chmod 700 "$(dirname "$CFG")" 2>/dev/null || true
touch "$CFG"

TMP=$(mktemp)
trap 'rm -f "$TMP"' EXIT

awk -v a="$ALIAS" '
    $1 == "Host" && $2 == a && NF == 2 { skip = 1; next }
    ($1 == "Host" || $1 == "Match") { skip = 0 }
    !skip
' "$CFG" > "$TMP"

while [ -s "$TMP" ] && [ -z "$(tail -c1 "$TMP" | tr -d '\n')" ] && [ "$(tail -n1 "$TMP")" = "" ]; do
    sed -i '$ d' "$TMP"
done

{
    cat "$TMP"
    [ -s "$TMP" ] && echo
    echo "Host $ALIAS"
    echo "  HostName 127.0.0.1"
    echo "  Port $PORT"
    echo "  User $LOGIN"
    echo "  ControlMaster auto"
    echo "  ControlPath ~/.ssh/cm-%C"
    echo "  ControlPersist $PERSIST"
} > "$TMP.new"

if ! cmp -s "$TMP.new" "$CFG"; then
    cp -p "$CFG" "$CFG.bak.$(date +%m%d_%H%M%S)"
    cat "$TMP.new" > "$CFG"
fi
rm -f "$TMP.new"
chmod 600 "$CFG"

n=$(grep -cE "^Host[[:space:]]+$ALIAS[[:space:]]*$" "$CFG" || true)
[ "$n" = "1" ] || { echo "expected exactly one Host $ALIAS block, found $n"; exit 1; }

G=$(ssh -F "$CFG" -G "$ALIAS" 2>&1) || { echo "ssh cannot parse $CFG:"; echo "$G"; exit 1; }
echo "$G" | grep -iE '^(hostname|port|user|controlmaster|controlpersist) '

if command -v ss >/dev/null 2>&1; then
    if ss -tln 2>/dev/null | grep -qE "127\.0\.0\.1:$PORT\b"; then
        echo "tunnel: 127.0.0.1:$PORT is listening"
    else
        echo "tunnel: nothing listens on 127.0.0.1:$PORT (start the reverse tunnel from Windows first)"
    fi
fi

if [ "$CONNECT" -eq 1 ]; then
    ssh -F "$CFG" "$ALIAS" hostname
    ssh -F "$CFG" -O check "$ALIAS" 2>&1 || true
fi
