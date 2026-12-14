#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
case "${1:?settings test requires responses or chat_completions}" in
  responses) chat=false ;;
  chat_completions) chat=true ;;
  *) fail 'Unknown settings test protocol' ;;
esac
peer_start
export OPENAI_API_KEY=fixture OPENROUTER_API_KEY=fixture CAI_TEST_API_BASE_URL="$endpoint"
printf 'settings tool output\n' >"$work/data.txt"
catalog='{"models":[{"slug":"gpt-6-luna","display_name":"Luna","context_window":272000,"supported_in_api":true,"default_reasoning_level":"medium","supported_reasoning_levels":[{"effort":"low"},{"effort":"medium"},{"effort":"high"},{"effort":"max"}]},{"slug":"gpt-6.1-sol","display_name":"Sol","context_window":272000,"supported_in_api":true,"default_reasoning_level":"medium","supported_reasoning_levels":[{"effort":"low"},{"effort":"medium"},{"effort":"high"},{"effort":"xhigh"},{"effort":"max"},{"effort":"ultra"},{"effort":"persistent"}]},{"slug":"no-reasoning","supported_reasoning_levels":[]}]}'
settings_plan() { jq -n --argjson cat "$catalog" --argjson items "$1" --argjson chat "$chat" '{catalog:$cat,chat:$chat,plan:$items}' >"$root/plan"; plan "$(cat "$root/plan")"; }
requests_reached() { [[ $(requests) -ge $1 ]]; }
selection() {
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  json "$root/request" ".model == \"$1\" and (.reasoning_effort // .reasoning.effort) == \"$2\""
  # Assert the actual outbound developer instructions for both wire protocols,
  # including queued mid-turn settings and restoration from encrypted history.
  if [[ "$1" == gpt-6.1-sol ]]; then
    contains "$root/request" 'Default to using clear, concise paragraphs'
  elif [[ "$1" == gpt-6-luna ]]; then
    absent "$root/request" 'Default to using clear, concise paragraphs'
  fi
  contains "$root/request" 'an agent based on GPT-6.'
  contains "$root/request" 'CAI has no functions.exec orchestration'
}
  if [[ "$chat" == true ]]; then export CAI_TEST_CHAT_COMPLETIONS=1; else unset CAI_TEST_CHAT_COMPLETIONS; fi
  base=("$cli" -p openai --no-terminal --no-image-generation -C "$work")
  settings_plan '[]'; terminal_start -N
  send '/help\r'; expect manual.; contains "$term/text" /reasoning; contains "$term/text" /model
  send '/r\r'; expect max; expect 'Reasoning efforts advertised for gpt-6-luna:'
  settings_plan '["INITIAL settings response"]'; offset=$(wc -c <"$term/text"); send 'original settings session\r'; expect_turn "$offset" 'INITIAL settings response'; selection gpt-6-luna medium
  send '/model gpt-6.1-sol high\r'; expect 'Model changed to gpt-6.1-sol'
  send '/reasoning\r'; expect ultra
  expect persistent
  send '/reasoning persistent\r'; expect 'Reasoning effort changed to persistent'
  settings_plan '[{"tool":"read_file","arguments":{"path":"data.txt"}},"PERSISTENT settings response"]'
  offset=$(wc -c <"$term/text"); send 'use persistent reasoning\r'; expect_turn "$offset" 'PERSISTENT settings response'
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  if [[ "$chat" == true ]]; then
    selection gpt-6.1-sol persistent
  else
    tail -2 "$root/peer/requests.jsonl" | jq -se 'length == 2 and all(.[];
      .reasoning.experimental.persistent.deadline == "24h" and
      (.reasoning | has("effort") | not) and
      ([.tools[] | select(.type == "clock")] | length) == 1)' >/dev/null
  fi
  send '/reasoning xhigh\r'; expect 'Reasoning effort changed to xhigh'
  send '/model low\r'; expect 'Reasoning effort changed to low'
  send '/model gpt-6-luna\r'; expect 'Model changed to gpt-6-luna'
  send '/reasoning xhigh\r'; expect 'does not advertise reasoning effort xhigh'
  send '/reasoning persistent\r'; expect 'does not advertise reasoning effort persistent'
  send '/reasoning invalid\r'; expect 'unknown reasoning effort'
  send '/reasoning high extra\r'; expect 'use /reasoning EFFORT'
  send '/model gpt-6.1-sol high extra\r'; expect 'use /model MODEL'
  send '/model gpt-6.1-sol high\r'; expect 'reasoning effort high'
  settings_plan '[{"pause":true,"pause_text":"","tool":"read_file","arguments":{"path":"data.txt"}},"BOUNDARY settings response"]'
  count=$(requests)
  offset=$(wc -c <"$term/text"); send 'use a tool while switching settings\r'; wait_for requests_reached "$((count+1))"; selection gpt-6.1-sol high
  count=$(requests)
  send '/m gpt-6-luna low\r'; expect 'Q 1. /m gpt-6-luna low'
  send '/r high\r'; expect 'Q 2. /r high'
  send '/m\r'; expect 'Reasoning effort: high'; [[ $(requests) == "$count" ]]
  release; expect_turn "$offset" 'BOUNDARY settings response'; selection gpt-6-luna high
  expect 'Model changed to gpt-6-luna; reasoning effort high'
  absent "$term/feed" 'queued for the next safe model/tool boundary'
  [[ $(grep -Fc 'Model changed to gpt-6-luna; reasoning effort high' "$term/feed") == 1 ]]
  contains "$root/request" 'settings tool output'; absent "$root/request" /reasoning
  settings_plan '[{"pause":true,"tool":"read_file","arguments":{"path":"data.txt"}},"REASONING ONLY DONE"]'
  offset=$(wc -c <"$term/text"); send 'Apply reasoning at the tool seam\r'; expect 'STREAM in flight'
  send '/r low\r'; expect 'Q 1. /r low'
  release; expect_turn "$offset" 'REASONING ONLY DONE'; expect 'Reasoning effort changed to low'
  selection gpt-6-luna low
  absent "$term/feed" 'queued for the next safe model/tool boundary'
  send '/model gpt-6.1-sol ultra\r'; expect 'reasoning effort ultra'; terminal_close
  terminal_start; send '/model\r'; expect 'Reasoning effort: ultra'
  settings_plan '["RESUMED settings response"]'
  offset=$(wc -c <"$term/text"); send 'after resume\r'; expect_turn "$offset" 'RESUMED settings response'; selection gpt-6.1-sol ultra
  contains "$root/request" 'original settings session'
  send '/new\r'; expect 'New session'; expect 'ID:'; expect 'Workspace:'; expect '$ /new'
  absent "$term/feed" '--- session ---'
  send '/model\r'; expect 'Reasoning effort: medium'
  terminal_close
  terminal_start -N -m gpt-6.1-sol -r persistent
  send '/model\r'; expect 'Reasoning effort: persistent'
  send '/model no-reasoning\r'; expect 'Model changed to no-reasoning'
  send '/reasoning\r'; expect 'no reasoning-effort choices'
  send '/model unknown-model\r'; expect 'Model changed to unknown-model'
  send '/reasoning\r'; expect 'Model-specific reasoning choices are unavailable'
  send '/reasoning high\r'; expect 'Reasoning effort changed to high'
  settings_plan '["GENERIC DONE","KNOWN DONE"]'
  prompt 'check fallback' 'GENERIC DONE'
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  contains "$root/request" 'a coding agent working with the user'
  contains "$root/request" 'CAI has no functions.exec orchestration'
  absent "$root/request" 'an agent based on GPT'
  send '/model gpt-6-luna medium\r'; expect 'Model changed to gpt-6-luna'
  prompt 'switch back' 'KNOWN DONE'
  selection gpt-6-luna medium
  absent "$root/request" 'a coding agent working with the user'
  terminal_close
  base=("$cli" -p openrouter --no-terminal --no-image-generation -C "$work")
  terminal_start -N
  count=$(wc -l <"$root/peer/gets")
  send '/model\r'; expect "OpenRouter's large catalog is not listed"
  [[ $(wc -l <"$root/peer/gets") == "$count" ]]; terminal_close
# The account catalog contract is protocol-independent and runs once.
if [[ "$chat" == true ]]; then exit 0; fi
# Account catalog has no UI filtering, even beyond row 50 or client visibility fields.
mkdir -p "$root/.codex"
printf '%s\n' '{"auth_mode":"chatgpt","tokens":{"id_token":"eyJhbGciOiAibm9uZSJ9.eyJleHAiOiA0MTAyNDQ0ODAwfQ.sig","access_token":"eyJhbGciOiAibm9uZSJ9.eyJleHAiOiA0MTAyNDQ0ODAwfQ.sig","refresh_token":"fixture","account_id":"fixture"}}' >"$root/.codex/auth.json"
unset CAI_TEST_CHAT_COMPLETIONS
jq -n '{plan:[],catalog:{models:([range(70)|{slug:("catalog-model-"+tostring),context_window:272000,supported_in_api:true}]+[{slug:"gpt-6.1-sol"},{slug:"future-account-only-model",supported_in_api:false,visibility:"hide",minimum_client_version:"999.0.0"}])}}' >"$root/catalog"
plan "$(cat "$root/catalog")"
base=("$cli" -p chatgpt --auth-json "$root/.codex/auth.json" --no-terminal --no-image-generation -C "$work")
terminal_start -N; send '/model\r'; expect future-account-only-model; expect catalog-model-69; expect gpt-6.1-sol
absent "$term/text" 'Showing 50'
catalog='{"models":[{"slug":"gpt-6.3-astra","supported_reasoning_levels":[{"effort":"low"},{"effort":"persistent"}]}]}'
settings_plan '[{"tool":"curr_time","arguments":{}},"ASTRA DONE"]'
send '/model gpt-6.3-astra\r'; expect 'Model changed to gpt-6.3-astra'
send '/reasoning\r'; expect persistent
send '/reasoning persistent\r'; expect 'Reasoning effort changed to persistent'
prompt 'Astra request' 'ASTRA DONE'
tail -1 "$root/peer/requests.jsonl" >"$root/request"
json "$root/request" '.model == "gpt-6.3-astra" and .reasoning.effort == "disabled" and (.reasoning | has("experimental") | not)'
contains "$root/request" 'current_time'
tail -2 "$root/peer/requests.jsonl" | jq -se 'length == 2 and
  all(.[]; any(.tools[]; .type == "function" and .name == "curr_time") and
    all(.tools[]; .type != "clock")) and
  all(.[]; .instructions | contains("Avoid invented compound labels") and
    (split("<persistent_mode>") | length == 2)) and
  ([.[].instructions | capture("Current time is (?<start>[^.]+). The task deadline is (?<end>[^.]+)")] |
    length == 2 and (map(.end) | unique | length == 1) and
    ((.[0].end | fromdateiso8601) - (.[0].start | fromdateiso8601) == 86400))' >/dev/null
# No terminal or hosted clock is available. The runtime must sleep locally.
sleep_started() {
  logs
  jq -se --arg id "$1" 'any(.[]; .event=="tool_call_started" and .tool_call_id==$id)' "$root/logs.jsonl" >/dev/null
}
settings_plan '[{"tool":"sleep","arguments":{"duration_ms":25},"call_id":"short_wait"},"SLEPT"]'
prompt 'short pause' SLEPT
tail -1 "$root/peer/requests.jsonl" >"$root/request"
json "$root/request" 'any(.tools[]; .type=="function" and .name=="sleep") and
  any(.input[]; .type=="function_call_output" and .call_id=="short_wait" and
    (.output | fromjson | .elapsed_ms>=25 and .interrupted==false))'
settings_plan '[{"tool_calls":[
  {"tool":"sleep","arguments":{"duration_ms":0}},
  {"tool":"sleep","arguments":{"duration_ms":43200001}},
  {"tool":"sleep","arguments":{}},
  {"tool":"sleep","arguments":{"duration_ms":1.5}}]},"INVALID WAITS"]'
prompt 'invalid pauses' 'INVALID WAITS'
tail -1 "$root/peer/requests.jsonl" >"$root/request"
json "$root/request" '[.input[] | select(.type=="function_call_output" and (.output|contains("duration_ms must be")))] | length==4'
settings_plan '[{"tool":"sleep","arguments":{"duration_ms":43200000},"call_id":"steer_wait"},"AWAKE"]'
count=$(requests)
send 'long pause\r'; wait_for sleep_started steer_wait
[[ $(requests) == "$((count+1))" ]]
send 'RESUME_NOW\033\r'; expect AWAKE
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" RESUME_NOW
json "$root/request" 'any(.input[]; .type=="function_call_output" and .call_id=="steer_wait" and
    (.output | fromjson | .interrupted==true and .elapsed_ms<10000))'
# Steering already accepted during sampling must wake the subsequent sleep.
settings_plan '[{"pause":true,"pause_gate":"pre_sleep","pause_text":"BEFORE SLEEP\n\n","tool":"sleep","arguments":{"duration_ms":43200000},"call_id":"pre_wait"},"PREWAKE"]'
send 'pause before wait\r'; expect 'BEFORE SLEEP'
send 'PENDING_STEER\033\r'; expect 'S 1. PENDING_STEER'
touch "$root/peer/pre_sleep"
expect PREWAKE
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" PENDING_STEER
json "$root/request" 'any(.input[]; .type=="function_call_output" and .call_id=="pre_wait" and
    (.output | fromjson | .interrupted==true))'
# Ordinary Enter remains a queued turn and must not wake the current one.
settings_plan '[{"tool":"sleep","arguments":{"duration_ms":350},"call_id":"queue_wait"},"FIRST DONE","QUEUED DONE"]'
send 'wait with queued input\r'; wait_for sleep_started queue_wait
send 'QUEUE_AFTER_SLEEP\r'; expect 'QUEUED DONE'
tail -2 "$root/peer/requests.jsonl" | jq -se '
  any(.[0].input[]; .type=="function_call_output" and .call_id=="queue_wait" and
    (.output | fromjson | .interrupted==false and .elapsed_ms>=350)) and
  (.[0].input | tostring | contains("QUEUE_AFTER_SLEEP") | not) and
  (.[1].input | tostring | contains("QUEUE_AFTER_SLEEP"))' >/dev/null
settings_plan '[{"tool":"sleep","arguments":{"duration_ms":43200000},"call_id":"cancel_wait"},"UNEXPECTED REQUEST"]'
count=$(requests)
send 'cancel pause\r'; wait_for sleep_started cancel_wait
send '\033'; expect 'WARN: Turn stopped.'
[[ $(requests) == "$((count+1))" ]]
settings_plan '["NORMAL DONE"]'
send '/reasoning low\r'; expect 'Reasoning effort changed to low'
prompt 'Normal request' 'NORMAL DONE'
tail -1 "$root/peer/requests.jsonl" >"$root/request"
json "$root/request" '.reasoning.effort == "low" and (.instructions | contains("<persistent_mode>") | not)'
terminal_close
contains "$root/peer/gets" 'client_version=0.170.0'

export CAI_TEST_SLEEP_WORKER=1
terminal_start -N --subagent-steering
settings_plan '[{"tool":"run_worker","arguments":{"instructions":"Wait for direction"}},
  {"tool":"sleep","arguments":{"duration_ms":43200000},"call_id":"worker_wait"},
  "WORKER AWAKE","PARENT DONE"]'
send 'Delegate a pause\r'; wait_for sleep_started worker_wait
send 'WAKE_THE_WORKER\033\r'; expect 'PARENT DONE'
tail -2 "$root/peer/requests.jsonl" | jq -se '
  any(.[0].input[]; .type=="function_call_output" and .call_id=="worker_wait" and
    (.output | fromjson | .interrupted==true and .elapsed_ms<10000)) and
  (.[0].input | tostring | contains("WAKE_THE_WORKER"))' >/dev/null
settings_plan '[{"tool":"run_worker","arguments":{"instructions":"Wait again"}},
  {"pause":true,"pause_gate":"pre_worker","pause_text":"WORKER SAMPLING\n\n",
   "tool":"sleep","arguments":{"duration_ms":43200000},"call_id":"early_wait"},
  "EARLY WAKE","EARLY DONE"]'
send 'Delegate another pause\r'; expect 'WORKER SAMPLING'
send 'EARLY_DIRECTION\033\r'; expect 'S 1. EARLY_DIRECTION'
touch "$root/peer/pre_worker"; expect 'EARLY DONE'
tail -2 "$root/peer/requests.jsonl" | jq -se '
  any(.[0].input[]; .type=="function_call_output" and .call_id=="early_wait" and
    (.output | fromjson | .interrupted==true)) and
  (.[0].input | tostring | contains("EARLY_DIRECTION"))' >/dev/null
terminal_close
