#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start
terminal_start -N
send 'IDLE_CANCEL_DRAFT'; expect_prompt 'IDLE_CANCEL_DRAFT'
send '\033'
idle_editor_cleared() { [[ $(cat "$term/prompt") == '>' ]]; }
wait_for idle_editor_cleared
send '/status\r'; expect 'Metric'
absent "$term/text" 'Turn stopped.'
terminal_close

# One failed provider request produces one marked header. Diagnostic fields
# span execution records and replay with the same timestamps and content.
printf -v padding 'diagnostic padding %045d\n' {1..80}
plan "$(jq -nc --arg detail "Insufficient credits"$'\n'"$padding"'END OF CREDIT DETAIL' \
  '{plan:[{http_status:402,error_code:"402",error:$detail,error_request_id:"req_credits"}]}')"
terminal_start --utc -N
before=$(requests)
send 'exercise provider HTTP failure\r'
expect 'Worked for'
[[ $(requests) == $((before+1)) ]]
assert_credit_failure() {
  grep -E '^\* [0-9]{6}Z Turn failed \(HTTP 402\)$' "$term/feed" >"$1"
  [[ $(grep -Fc 'Turn failed' "$term/feed") == 1 ]]
  absent "$term/feed" 'Request failed'
  [[ $(grep -Fc 'END OF CREDIT DETAIL' "$term/feed") == 1 ]]
  [[ $(grep -Fc 'diagnostic padding' "$term/feed") == 80 ]]
  [[ $(grep -Fc 'req_credits' "$term/feed") == 1 ]]
  if grep -Eq '^[[:blank:]]*>[[:blank:]]*(Insufficient credits|diagnostic padding|END OF CREDIT DETAIL|req_credits)' "$term/feed"; then
    fail 'Raw provider output has a quote prefix'
  fi
  (( $(grep -aFo $'\033[91m*\033[0m ' "$term/raw" | wc -l) >= 1 ))
}
assert_credit_failure "$root/live-errors"
terminal_close
terminal_start --utc
assert_credit_failure "$root/replayed-errors"
cmp "$root/live-errors" "$root/replayed-errors"
[[ $(requests) == $((before+1)) ]]
terminal_close

for mode in malformed truncated provider_error cyber_policy cyber_notice cancel escape; do
  terminal_start -N
  case "$mode" in
    malformed) item='{"malformed":true}' ;;
    truncated) item='{"text":"PARTIAL truncated café λ.","truncated":true}' ;;
    provider_error) item='{"text":"PARTIAL provider-error café λ.","error":"fixture stream error"}' ;;
    cyber_policy|cyber_notice)
      item="{\"text\":\"PARTIAL policy response.\",\"error\":\"Provider cybersecurity notice\",\"error_code\":\"$mode\",\"error_event\":\"response.failed\",\"error_request_id\":\"req_$mode\"}"
      ;;
    *) item='{"pause":true,"text":"STALE cancelled tail."}' ;;
  esac
  if [[ "$mode" == cyber_policy || "$mode" == cyber_notice ]]; then
    plan "{\"plan\":[$item,\"Diagnostic explanation for this incident\"]}"
  else
    plan "{\"plan\":[$item]}"
  fi
  send "exercise $mode\r"
  if [[ "$mode" == cancel || "$mode" == escape ]]; then
    expect 'STREAM in flight'
    if [[ "$mode" == cancel ]]; then send '\003'; else send '\033'; fi
    expect 'Worked for'
    expect 'WARN: Turn stopped.'
    release
  fi
  expect 'Worked for'
  absent "$term/text" '[reasoning]'
  if [[ "$mode" == provider_error ]]; then expect 'fixture stream error'; fi
  if [[ "$mode" == cyber_policy || "$mode" == cyber_notice ]]; then
    # Socket frontends render the durable failure fields; runtime logger
    # summaries are not a second source of session presentation.
    expect 'Security notice'
    contains "$term/feed" '* Security notice'
    [[ $(grep -Fc 'Security notice' "$term/feed") == 1 ]]
    absent "$term/feed" 'Request failed'
    absent "$term/feed" 'Turn failed'
    absent "$term/feed" 'CAI automatic policy diagnostic'
    (( $(grep -aFo $'\033[93m*\033[0m ' "$term/raw" | wc -l) >= 1 ))
    expect 'Provider cybersecurity notice'
    expect "req_$mode"
    expect 'Diagnostic explanation for this incident'
    logs
    jq -se --arg code "$mode" 'any(.[]; .lvl == "error" and .msg == "cai.response.provider_error" and .provider_code == $code and .request_id == ("req_" + $code) and .detail == "Provider cybersecurity notice")' "$root/logs.jsonl" >/dev/null
  fi
  plan '{"plan":["RECOVERED café λ.\n\n"]}'
  send "recover $mode\r"; expect 'RECOVERED café λ.'
  absent "$term/text" 'STALE cancelled tail.'
  terminal_close
done

# Cancellation during the explanation ends it without a recursive diagnostic.
terminal_start -N
plan '{"plan":[{"error":"Provider incident","error_code":"cyber_policy"},{"pause":true,"text":"CANCELLED DIAGNOSTIC TAIL"}]}'
before=$(requests)
send 'diagnostic cancellation\r'
expect 'STREAM in flight'
send '\003'
expect 'Worked for'
release
[[ $(requests) == $((before+2)) ]]
absent "$term/text" 'CANCELLED DIAGNOSTIC TAIL'
terminal_close

# Policy diagnostics stop automation, while an explicit user turn remains a
# normal agent turn even when a goal exists; restrictions must not leak.
terminal_start -N
plan '{"plan":[{"error":"Provider incident","error_code":"cyber_policy"},"Goal diagnostic finished"]}'
before=$(requests)
send '/goal new Diagnose interrupted goal\r'
expect 'Goal diagnostic finished'
expect 'Worked for'
[[ $(requests) == $((before+2)) ]]
printf 'MANUAL_READ_MARKER\n' >"$work/tracked.txt"
# Settle the goal inside this turn, before an automatic continuation can start.
# The following restart deliberately tests an idle, paused session.
plan '{"plan":["__read_file__",{"tool":"update_goal","arguments":{"status":"paused"}},"Manual followup finished"]}'
send 'Please proceed with my next task\r'
expect_assistant 'Manual followup finished'
expect 'goal=paused'
jq -s '.[-1]' "$root/peer/requests.jsonl" >"$root/manual-request"
contains "$root/manual-request" MANUAL_READ_MARKER
json "$root/manual-request" 'any(.tools[]; .name == "apply_patch")'
terminal_close
before=$(requests)
terminal_start
[[ $(requests) == "$before" ]] || fail 'Resume restarted work automatically'
plan '{"plan":["Manual resumed followup finished"]}'
send 'Another explicit user request\r'
expect_assistant 'Manual resumed followup finished'
terminal_close
logs
jq -se '[.[]|select(.event == "run_cancelled")]|length == 2' "$root/logs.jsonl" >/dev/null
jq -se 'all(.[]|select(.event == "run_cancelled"); .lvl == "warn" and .msg == "Turn stopped.")' "$root/logs.jsonl" >/dev/null

# Headless invocations report provider failures through pslog on stderr and
# exit unsuccessfully even when the automatic diagnostic succeeds.
for code in cyber_policy cyber_notice; do
  plan "{\"plan\":[{\"error\":\"Provider cybersecurity notice\",\"error_code\":\"$code\",\"error_request_id\":\"req_$code\"},\"Diagnostic explanation\"]}"
  before=$(requests)
  run -Nn -i "exercise $code"
  bad
  [[ $(stdout_text) == 'Diagnostic explanation' ]] || fail 'Missing diagnostic final output'
  [[ $(requests) == $((before+2)) ]] || fail 'Unexpected provider request count'
  jq -se --arg code "$code" 'any(.[]; .event == "request.failed" and .field == "provider_code" and .msg == $code) and any(.[]; .event == "request.failed" and .field == "request_id" and .msg == ("req_" + $code))' "$root/stderr" >/dev/null
  logs
  jq -se --arg code "$code" 'any(.[]; .lvl == "error" and .msg == "cai.response.provider_error" and .provider_code == $code and .request_id == ("req_" + $code) and .detail == "Provider cybersecurity notice")' "$root/logs.jsonl" >/dev/null
  absent "$root/stderr" cai.http.transport_error
done
