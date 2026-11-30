#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start

# SDK initialization must admit competing first opens of the encrypted store.
"${base[@]}" --state-dir "$root/concurrent" --list-all >"$root/first.out" 2>"$root/first.err" &
first=$!
run --state-dir "$root/concurrent" --list-all
if ! wait "$first"; then
  cat "$root/first.err" >&2
  fail 'First Pouch open failed'
fi
ok
[[ -f "$root/concurrent/pouch" && -s "$root/concurrent/pouch.key" ]]
[[ ! -e "$root/concurrent/pouch.init.lock" ]]

plan '{"plan":["DURABLE SESSION ANSWER"]}'
run -Nni 'durable session prompt'; ok
run --list-all; ok
cp "$root/stdout" "$root/list"
id=$(awk 'NR == 1 {print $1}' "$root/list")
[[ -n "$id" ]]
store="$root/state/cai/pouch"
key="$root/state/cai/pouch.key"
[[ -f "$store" && -s "$key" ]]
[[ ! -e "$store.cai-locks" && ! -e "$store.init.lock" ]]
cp "$key" "$root/original-key"
run --state-dir "$root/other-store" --list; ok
cmp -s "$key" "$root/other-store/pouch.key" && fail 'Different stores must have different keys'

# The SDK guards belong to the store inode, including through alternate names.
ln "$store" "$root/hard-link"
run --lockd "pouch://$root/hard-link" --list-all; ok
cmp "$root/stdout" "$root/list"
[[ ! -e "$root/hard-link.cai-locks" ]]
rm "$root/hard-link"
run --list-all; ok; cmp "$root/stdout" "$root/list"

# Opening a store ignores leftover CAI lock directories, even during use.
terminal_start
expect 'DURABLE SESSION ANSWER'
mkdir -m 700 "$store.cai-locks" "$store.cai-locks/.lease-guards"
printf 'obsolete lock' >"$store.cai-locks/.lease-guards/old-lock"
run --list-all; ok
cmp "$root/stdout" "$root/list"
[[ $(cat "$store.cai-locks/.lease-guards/old-lock") == 'obsolete lock' ]]
terminal_close

# Refuse access with the wrong key and recover the session with the correct
# key without replacing the container or generating another key.
identity=$(stat -c '%d:%i' "$store")
for mode in missing malformed wrong; do
  case "$mode" in
    missing) mv "$key" "$root/displaced-key" ;;
    malformed) printf 'invalid key\n' >"$key" ;;
    wrong) cp "$root/other-store/pouch.key" "$key" ;;
  esac
  run --list-all; bad
  contains "$root/stderr" 'key'
  [[ $(stat -c '%d:%i' "$store") == "$identity" ]]
  if [[ "$mode" == missing ]]; then
    [[ ! -e "$key" ]]
    mv "$root/displaced-key" "$key"
  else
    cp "$root/original-key" "$key"
    chmod 600 "$key"
  fi
  run --list-all; ok
  cmp "$root/stdout" "$root/list"
  cmp "$key" "$root/original-key"
done
run --export "$id"; ok
contains "$root/data/cai/exports/$id/$id.md" 'DURABLE SESSION ANSWER'
contains "$root/data/cai/exports/$id/$id.jsonl" 'durable session prompt'
count=$(requests)
terminal_start
expect 'DURABLE SESSION ANSWER'
send '/resume\r'; expect "$id"
terminal_close
[[ $(requests) == "$count" ]]
plan '{"plan":["RESUMED AFTER RECOVERY"]}'
run -ni 'continue after recovering the key'; ok
contains "$root/stdout" 'RESUMED AFTER RECOVERY'
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" 'durable session prompt'
contains "$root/request" 'DURABLE SESSION ANSWER'
