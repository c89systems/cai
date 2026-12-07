#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start

protocol=$1
phases='[{"text":"- FIRSTWORD ","gate":"FIRSTWORD"},
         {"text":"CAFÉ ","gate":"CAFÉ"},
         {"text":"THIRDWORD ","gate":"THIRDWORD"},
         {"text":"**STYLEWORD** f","gate":"STYLEWORD"},
         {"text":"inishes the first item.\n- LASTWORD completes the response."}]'
case "$protocol" in
  websocket)
    base+=(--endpoint "${endpoint/http:/ws:}")
    plan "$(jq -nc --argjson phases "$phases" '{gated_output:$phases}')"
    ;;
  responses|chat_completions)
    printf '[client]\napi_protocol = %s\n' "$protocol" >"$root/protocol.ini"
    base+=(--config "$root/protocol.ini")
    filter='{chat:($protocol == "chat_completions"), plan:[{gated_output:$phases}]}'
    config=$(jq -nc --arg protocol "$protocol" --argjson phases "$phases" "$filter")
    plan "$config"
    ;;
esac

terminal_start -N
send 'Stream a Markdown list\r'
# A finished plain word must be visible at its space. The emphasized word
# gets one character of lookahead, and must appear before that word ends.
for word in FIRSTWORD CAFÉ THIRDWORD STYLEWORD; do
  wait_for has "$term/feed" "$word"
  absent "$term/feed" LASTWORD
  absent "$term/message" 'Worked for'
  touch "$root/peer/$word"
done
expect LASTWORD
expect 'Worked for'
contains "$term/feed" 'FIRSTWORD CAFÉ THIRDWORD STYLEWORD finishes the first item.'
terminal_close
