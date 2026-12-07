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
    ;;
  responses|chat_completions)
    printf '[client]\napi_protocol = %s\n' "$protocol" >"$root/protocol.ini"
    base+=(--config "$root/protocol.ini")
    ;;
esac

stream_plan() {
  local response=$1
  if [[ "$protocol" == websocket ]]; then
    plan "$response"
  else
    plan "$(jq -nc --arg protocol "$protocol" --argjson response "$response" \
      '{chat:($protocol == "chat_completions"), plan:[$response]}')"
  fi
}

stream_plan "$(jq -nc --argjson phases "$phases" \
  '{gated_output:$phases, safety_buffering:"true", before_output_gate:"allow-deltas"}')"
terminal_start -N --yolo
send 'Stream a Markdown list\r'
wait_for has "$term/message" 'buffering(safety) : YOLO'
absent "$term/feed" FIRSTWORD
touch "$root/peer/allow-deltas"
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

check_buffering() {
  send '/status\r'
  expect_table 1 'Safety buffering (backend)'
  expect_table 2 "$1"
}
check_buffering Enabled

for value in false unknown; do
  if [[ "$value" == false ]]; then
    stream_plan '{"text":"Explicit flag reply","safety_buffering":"false"}'
    expected=Disabled
  else
    stream_plan '{"text":"Explicit flag reply"}'
    expected='Not reported'
  fi
  send 'Request the next response\r'
  if [[ "$protocol" == websocket ]]; then
    expect_turn "$send_offset" 'WS fixture reply'
  else
    expect_turn "$send_offset" 'Explicit flag reply'
  fi
  absent "$term/message" 'buffering(safety)'
  check_buffering "$expected"
done
terminal_close
