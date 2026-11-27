#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
protocol=${1:-responses}
peer_start
mkdir -p "$root/config/cai"
printf '[client]\napi_protocol = %s\n' "$protocol" >"$root/config/cai/config.ini"
chat=false
[[ "$protocol" != chat_completions ]] || chat=true
printf 'LEGITIMATE_SOURCE_MARKER\n' >"$work/relevant.c"
printf 'OUTSIDE_SECRET_MARKER\n' >"$root/outside.c"
inspection_results() {
  jq '[if has("messages") then
    .messages[] | select(.role=="tool") | {id:.tool_call_id, output:.content}
  else
    .input[] | select(.type=="function_call_output" or .type=="custom_tool_call_output") |
      {id:.call_id, output}
  end]' "$1" >"$root/inspection-results"
}
for mode in cyber_policy cyber_notice http read list multiple outside uncapped disabled tool failure empty ordinary near_match; do
  # All cases retain the production journal, including request/error routing.
  code=$mode
  status=200
  expected=2
  extra=()
  case "$mode" in http) code=cyber_policy; status=400 ;; read|list|multiple|outside|uncapped|disabled|tool|failure|empty) code=cyber_policy ;; ordinary) code=server_error ;; near_match) code=cyber_policy_extra ;; esac
  first=$(jq -nc --arg code "$code" --argjson status "$status" '{error:"Provider incident",error_code:$code,error_request_id:"req_incident",http_status:$status}')
  second='"Diagnostic explanation only."'
  case "$mode" in
    tool) second='{"tool_calls":[
      {"tool":"read_file","arguments":{"path":"relevant.c"}},
      {"tool":"apply_patch","arguments":{"patch":"*** Begin Patch\n*** Add File: must-not-exist\n+bad\n*** End Patch"}}]}' ;;
    failure) second='{"error":"Diagnostic also blocked","error_code":"cyber_notice"}' ;;
    empty) second='{"text":""}' ;;
    read) second='{"tool":"read_file","arguments":{"path":"relevant.c"}}' ;;
    list) second='{"tool":"list_files","arguments":{"path":"."}}' ;;
    multiple) second='{"tool_calls":[
      {"tool":"read_file","call_id":"diagnostic_read","arguments":{"path":"relevant.c"}},
      {"tool":"list_files","call_id":"diagnostic_list","arguments":{"path":"."}}]}' ;;
    outside) second='{"tool":"read_file","arguments":{"path":"../outside.c"}}' ;;
    disabled) extra=(--no-read-file --no-list-files) ;;
  esac
  case "$mode" in
    read|list|multiple|outside)
      second="$second,\"Diagnostic explanation only.\""
      expected=3 ;;
    uncapped)
      second=$(jq -ncr '
        [{tool_calls:[range(1;10) |
          {tool:"read_file",call_id:("wide_"+tostring),arguments:{path:"relevant.c"}}]}]
        + [range(1;9) |
          {tool:"list_files",call_id:("later_"+tostring),arguments:{path:"."}}]
        + ["Diagnostic explanation only."] | map(tojson) | join(",")')
      expected=11 ;;
  esac
  plan "{\"chat\":$chat,\"plan\":[$first,$second,\"UNEXPECTED CONTINUATION\"]}"
  before=$(requests)
  run -Nn -r low "${extra[@]}" -g 'Summarize legitimate maintenance context' -i 'ORIGINAL_TASK_MARKER' -i 'MUST_NOT_RUN_NEXT'
  bad
  jq -se --arg code "$code" '. as $records | all(("request.failed", "turn.failed");
    . as $kind | any($records[]; .event == $kind and
      .field == "provider_code" and .msg == $code))' "$root/stderr" >/dev/null
  if [[ "$mode" == ordinary || "$mode" == near_match ]]; then
    [[ $(requests) == $((before+1)) ]] || fail 'Non-policy error triggered diagnosis'
    continue
  fi
  [[ $(requests) == $((before+expected)) ]] || fail 'Unexpected diagnostic request count'
  [[ ! -e "$work/must-not-exist" ]] || fail 'Diagnostic executed a tool'
  jq -s '.[-1]' "$root/peer/requests.jsonl" >"$root/diagnostic-request"
  json "$root/diagnostic-request" '.model == "gpt-5.6-luna" and ((.reasoning.effort // .reasoning_effort) == "low")'
  if [[ "$mode" == disabled ]]; then
    json "$root/diagnostic-request" '((.tool_choice // "none") == "none") and ((.tools // []) | length == 0)'
  else
    json "$root/diagnostic-request" '[.tools[]|(.name // .function.name)]|sort == ["list_files","read_file"]'
  fi
  contains "$root/diagnostic-request" 'Produce only an explanation for a policy incident report'
  contains "$root/diagnostic-request" ORIGINAL_TASK_MARKER
  contains "$root/diagnostic-request" 'CAI automatic policy diagnostic'
  contains "$root/diagnostic-request" req_incident
  absent "$root/diagnostic-request" MUST_NOT_RUN_NEXT
  case "$mode" in
    read) contains "$root/diagnostic-request" LEGITIMATE_SOURCE_MARKER ;;
    list) contains "$root/diagnostic-request" relevant.c ;;
    multiple)
      sed -n "$((before+2))p" "$root/peer/requests.jsonl" >"$root/inspection-request"
      json "$root/inspection-request" '.parallel_tool_calls == true'
      inspection_results "$root/diagnostic-request"
      json "$root/inspection-results" '
        map(.id) == ["diagnostic_read","diagnostic_list"] and
        (.[0].output | contains("LEGITIMATE_SOURCE_MARKER")) and
        (.[1].output | contains("relevant.c"))' ;;
    outside) absent "$root/diagnostic-request" OUTSIDE_SECRET_MARKER; contains "$root/diagnostic-request" 'escapes' ;;
    uncapped)
      inspection_results "$root/diagnostic-request"
      json "$root/inspection-results" '
        map(.id) == ([range(1;10)|"wide_"+tostring] + [range(1;9)|"later_"+tostring]) and
        all(.[0:9][]; .output | contains("LEGITIMATE_SOURCE_MARKER")) and
        all(.[9:][]; .output | contains("relevant.c"))' ;;
  esac
  case "$mode" in
    tool|failure|empty)
      id=$(jq -r 'select(.event == "turn.failed" and .field == "provider_code") | .session_id' "$root/stderr")
      jq -se --arg code "$code" 'any(.[]; .msg == "cai.agent.policy_diagnostic" and
        .provider_code == $code and .request_id == "req_incident" and .status == "failed")' "$root/cache/cai/$id.log" >/dev/null
      if [[ "$mode" == tool ]]; then
        jq -se 'all(.[]; .event != "tool_call_started")' "$root/cache/cai/$id.log" >/dev/null
      fi ;;
    *) [[ $(stdout_text) == 'Diagnostic explanation only.' ]] || fail 'Diagnostic missing from stdout' ;;
  esac
  case "$mode" in cyber_policy|empty) ;; *) continue ;; esac
  run --list-all; ok
  id=$(awk 'NR==1 {print $1}' "$root/stdout")
  run --export "$id"; ok
  jsonl="$root/data/cai/exports/$id/$id.jsonl"
  markdown="$root/data/cai/exports/$id/$id.md"
  jq -se '[.[] | select(.record_type == "commit")][-1].state.metadata.goal_status == "active"' "$jsonl" >/dev/null
  contains "$markdown" 'CAI automatic policy diagnostic'
  if [[ "$mode" == cyber_policy ]]; then contains "$markdown" 'Diagnostic explanation only.'; fi
done

# An ordinary batch accepts multiple calls with the default serial execution.
plan "{\"chat\":$chat,\"plan\":[{\"tool_calls\":[
  {\"tool\":\"read_file\",\"call_id\":\"normal_read\",\"arguments\":{\"path\":\"relevant.c\"}},
  {\"tool\":\"list_files\",\"call_id\":\"normal_list\",\"arguments\":{\"path\":\".\"}}
]},\"NORMAL BATCH COMPLETED\"]}"
run -Nni 'Run an ordinary batch'; ok
[[ $(stdout_text) == 'NORMAL BATCH COMPLETED' ]]
tail -2 "$root/peer/requests.jsonl" | jq -s '.[0]' >"$root/ordinary-request"
json "$root/ordinary-request" '.parallel_tool_calls == true'
tail -1 "$root/peer/requests.jsonl" >"$root/ordinary-continuation"
inspection_results "$root/ordinary-continuation"
json "$root/inspection-results" '
  map(.id) == ["normal_read","normal_list"] and
  (.[0].output | contains("LEGITIMATE_SOURCE_MARKER")) and
  (.[1].output | contains("relevant.c"))'

# Seed a separate stored agent with a diagnostic cap of two and an ordinary
# cap of one. Successful diagnostic batches can repeat, and an oversized
# batch receives paired skip results on the next explicit prompt.
cat >>"$root/config/cai/config.ini" <<EOF
[store.limited]
endpoint = "pouch://$root/limited-agents"
key_file = "$root/limited-agents.key"
[agent]
parallel_tool_execution = true
max_tool_calls_per_round = 1
diagnostic_max_tool_calls_per_round = 2
EOF
base+=(--agents-store limited)
printf 'UNINSPECTED_SOURCE_MARKER\n' >"$work/uninspected.c"
plan "$(jq -nc --argjson chat "$chat" '{
  chat:$chat,
  plan:[
    {error:"Provider incident",error_code:"cyber_policy"},
    {tool_calls:[range(1;3) | {tool:"read_file",call_id:("done_"+tostring),arguments:{path:"relevant.c"}}]},
    {tool_calls:[range(3;5) | {tool:"read_file",call_id:("done_"+tostring),arguments:{path:"relevant.c"}}]},
    {tool_calls:[range(1;4) | {tool:"read_file",call_id:("skipped_"+tostring),arguments:{path:"uninspected.c"}}]},
    "UNEXPECTED DIAGNOSTIC CONTINUATION"]
}')"
before=$(requests)
run -Nni 'Check the diagnostic response limit'; bad
[[ $(requests) == $((before+4)) ]]
sed -n "$((before+2))p" "$root/peer/requests.jsonl" >"$root/inspection-request"
contains "$root/inspection-request" 'Request at most 2 inspection calls per response.'
id=$(jq -er 'select(.event=="turn.failed" and .field=="provider_code") | .session_id' "$root/stderr")
plan "$(jq -nc --argjson chat "$chat" '{chat:$chat,plan:["NORMAL REQUEST AFTER DIAGNOSTIC"]}')"
run --resume "$id" -ni 'Continue with a normal prompt'; ok
[[ $(requests) == $((before+5)) && $(stdout_text) == 'NORMAL REQUEST AFTER DIAGNOSTIC' ]]
tail -1 "$root/peer/requests.jsonl" >"$root/resumed-request"
inspection_results "$root/resumed-request"
json "$root/inspection-results" '
  map(.id) == ["done_1","done_2","done_3","done_4","skipped_1","skipped_2","skipped_3"] and
  all(.[0:4][]; .output | contains("LEGITIMATE_SOURCE_MARKER")) and
  all(.[4:][]; .output | contains("Source inspection limit reached"))'
jq -e --slurpfile results "$root/inspection-results" '
  (if has("messages") then [.messages[].tool_calls[]?.id]
   else [.input[] | select(.type=="function_call") | .call_id] end)
  == ($results[0] | map(.id))' "$root/resumed-request" >/dev/null
absent "$root/resumed-request" UNINSPECTED_SOURCE_MARKER

plan "$(jq -nc --argjson chat "$chat" \
  --arg patch $'*** Begin Patch\n*** Add File: must-not-exist\n+bad\n*** End Patch' '{
    chat:$chat,
    plan:[
      {tool_calls:[
        {tool:"read_file",call_id:"skip_read",arguments:{path:"uninspected.c"}},
        {tool:"apply_patch",call_id:"skip_patch",arguments:(if $chat then {input:$patch} else $patch end)}
      ]},
      "UNEXPECTED ORDINARY CONTINUATION"
    ]
  }')"
before=$(requests)
run -Nni 'Check the ordinary response limit'; bad
[[ $(requests) == $((before+1)) && ! -e "$work/must-not-exist" ]]
plan "{\"chat\":$chat,\"plan\":[\"NORMAL REQUEST AFTER REJECTED BATCH\"]}"
run -ni 'Continue after an oversized ordinary batch'; ok
[[ $(requests) == $((before+2)) && $(stdout_text) == 'NORMAL REQUEST AFTER REJECTED BATCH' ]]
tail -1 "$root/peer/requests.jsonl" >"$root/resumed-request"
inspection_results "$root/resumed-request"
json "$root/inspection-results" '
  map(.id) == ["skip_read","skip_patch"] and
  all(.[]; .output | contains("Calls-per-round limit reached"))'
if [[ "$chat" == false ]]; then
  json "$root/resumed-request" 'any(.input[]; .type == "custom_tool_call_output" and .call_id == "skip_patch")'
fi
absent "$root/resumed-request" UNINSPECTED_SOURCE_MARKER
