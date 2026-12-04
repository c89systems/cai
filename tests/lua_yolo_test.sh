#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
runner=$cli
peer_start
printf 'LUA_YOLO_OUTSIDE\n' >"$root/outside"
network_mode=
fixture='{"plan":[{"tool":"read_file","arguments":{"path":"../outside"}},"LUA YOLO DONE"]}'
if [[ $(uname -s) == Linux ]]; then
  network_mode=full
  network_command="cat ../outside; curl --noproxy '*' -fsS --max-time 2 '$endpoint/lua-terminal-network'"
  fixture=$(jq -c --arg cmd "$network_command" '.plan += [
    {tool:"exec_command",arguments:{cmd:$cmd,yield_time_ms:3000}},
    "LUA NETWORK DONE"]' <<<"$fixture")
fi
plan "$fixture"
"$runner" "$support/lua/yolo.lua" "$endpoint" "$work" "$network_mode"
sed -n '2p' "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" LUA_YOLO_OUTSIDE
if [[ $network_mode == full ]]; then
  contains "$root/peer/gets" /lua-terminal-network
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  absent "$root/request" LUA_YOLO_OUTSIDE
fi
