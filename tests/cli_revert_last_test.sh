#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
protocol=${1:-responses}
peer_start
printf '[client]\napi_protocol = %s\n' "$protocol" >"$root/protocol.ini"
base+=(--config "$root/protocol.ini")
chat=false; [[ "$protocol" != chat_completions ]] || chat=true
revert_plan() { plan "$(jq -n --argjson chat "$chat" "{chat:\$chat, plan:$1}")"; }
revert_plan '["KEEP_REPLY","OLD_REPLY","EDITED_REPLY"]'
terminal_start -N
send '/revert_last\r'; expect 'No editable last prompt'
[[ $(requests) == 0 ]]
prompt KEEP_INPUT KEEP_REPLY
send '\033[200~Original first €\nOriginal second\033[201~\r'
expect_assistant OLD_REPLY
send '/revert_last\r'; expect_prompt 'Original second'
expect 'Edit and submit the restored draft.'
[[ $(requests) == 2 ]]
send ' revised\r'; expect_assistant EDITED_REPLY
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" KEEP_INPUT
jq -e --arg prompt $'Original first €\nOriginal second revised' \
  'any(.. | strings; . == $prompt)' "$root/request" >/dev/null
absent "$root/request" OLD_REPLY

for mode in replace discard; do
  revert_plan '[{pause:true,pause_text:"ACTIVE_REVERT_STREAM\n\n"}]'
  send "CANCELLED_$mode\r"; expect ACTIVE_REVERT_STREAM
  before=$(requests)
  send "LATER_$mode\r"; expect "Q 1. LATER_$mode"
  if [[ "$mode" == replace ]]; then
    send 'LATER_STEER\033\r'; expect 'S 2. LATER_STEER'
  fi
  send '/revert_last\r'; expect_prompt "CANCELLED_$mode"
  expect 'Edit and submit the restored draft.'
  [[ $(requests) == "$before" ]]
  send '\025'; wait_for grep -qx '>' "$term/prompt"
  [[ $(requests) == "$before" ]]
  release
  if [[ "$mode" == replace ]]; then
    revert_plan '["REPLACEMENT_REPLY","LATER_REPLY","LATER_STEER_REPLY"]'
    send 'REPLACEMENT_INPUT\r'; expect_assistant LATER_STEER_REPLY
    [[ $(requests) == $((before+3)) ]]
    sed -n "$((before + 1))p" "$root/peer/requests.jsonl" >"$root/request"
    contains "$root/request" REPLACEMENT_INPUT
    contains "$root/request" EDITED_REPLY
    absent "$root/request" CANCELLED_replace
    absent "$root/request" LATER_replace
    absent "$root/request" LATER_STEER
    sed -n "$((before + 2))p" "$root/peer/requests.jsonl" >"$root/request"
    contains "$root/request" REPLACEMENT_REPLY
    contains "$root/request" LATER_replace
    absent "$root/request" LATER_STEER
    tail -1 "$root/peer/requests.jsonl" >"$root/request"
    contains "$root/request" LATER_REPLY
    contains "$root/request" LATER_STEER
  else
    terminal_close
    revert_plan '["RESUMED_LATER_REPLY","FRESH_REPLY"]'
    terminal_start
    send '/status\r'; expect 'Session'
    [[ $(requests) == "$before" ]]
    send 'FRESH_INPUT\r'; expect_assistant FRESH_REPLY
    [[ $(requests) == $((before+2)) ]]
    sed -n "$((before + 1))p" "$root/peer/requests.jsonl" >"$root/request"
    contains "$root/request" LATER_discard
    absent "$root/request" CANCELLED_discard
    absent "$root/request" FRESH_INPUT
  fi
done
terminal_close
