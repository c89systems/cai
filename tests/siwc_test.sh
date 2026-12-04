#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
"${CAI_TEST_PYTHON:-python3}" "$support/fixtures/siwc_peer.py" "$root" >"$root/peer.log" 2>&1 & peer_pid=$!
wait_for test -s "$root/issuer"
"$cli" "$(cat "$root/issuer")" "$root" >"$root/stdout"
contains "$root/stdout" 'SIWC OK'
jq -se 'length == 1 and
  .[0].authorization == "Bearer renewed-access" and
  .[0].originator == null and
  (.[0].body | .store == false and .stream == true and
   (has("max_output_tokens") or has("max_tool_calls") | not) and
   .tools == [{type:"namespace",name:"cai",description:"Tools available in this CAI session",
               tools:[{type:"function",name:"local_tool",description:"Fixture tool",
                       parameters:{type:"object",properties:{}},strict:false}]}])' "$root/responses.jsonl" >/dev/null
jq -se '[.[] | select(.grant_type == "refresh_token")] | length == 1' "$root/grants.jsonl" >/dev/null
