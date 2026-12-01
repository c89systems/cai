#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
revision=${1:-2025-11-25}
peer_start
cat >"$root/forms.ini" <<INI
[mcp.forms]
endpoint = "${endpoint%/v1}/mcp/forms"
protocol_version = "$revision"
eager = true
require_tool_approval = true
approval_timeout_ms = 5000
timeout_ms = 600
INI
base+=(--mcp --config "$root/forms.ini")
tool_calls() {
  jq -es --argjson count "$1" 'map(select(.request.method == "tools/call" and
    .request.params.requestState? == null)) | length == $count' \
    "$root/peer/mcp_requests.jsonl" >/dev/null
}
decision() {
  jq -es --arg action "$1" 'any(.[]; (.request.result? // .request.params.inputResponses.approval?) ==
    (if $action == "accept" then {action:$action,content:{}} else {action:$action} end))' \
    "$root/peer/mcp_requests.jsonl" >/dev/null
}
review() {
  expect 'Alt+A review'
  send '\033a'
  expect "$1"
}

plan '{"plan":[{"tool":"mcp_5_forms_echo","arguments":{"text":"first review"}},"Tool was declined"]}'
terminal_start -N
wait_for has "$root/peer/mcp_requests.jsonl" 'tools/list'
send 'Check one invocation\r'
review 'Allow this MCP tool call?'
expect 'first review'
tool_calls 0
send 'lx'
expect 'Tool was declined'
expect 'Worked for'
tool_calls 0

plan '{"mcp":{"forms":{"elicitation":{"message":"Review the remote operation","requestedSchema":{"type":"object","properties":{}}}}},
       "plan":[{"tool":"mcp_5_forms_echo","arguments":{"text":"second review"}},"Tool finished"]}'
send 'Check an approved invocation\r'
review 'Allow this MCP tool call?'
expect 'second review'
send 'x'
wait_for tool_calls 1
review 'Review the remote operation'
sleep 1.2
send 'x'
expect 'Tool finished'
expect 'Worked for'
decision accept
tool_calls 1
if [[ "$revision" == 2025-11-25 ]]; then
  jq -es 'any(.[]; .request.method == "initialize" and .request.params.capabilities.elicitation.form == {})' \
    "$root/peer/mcp_requests.jsonl" >/dev/null
else
  jq -es 'any(.[]; .request.method == "server/discover" and
    .request.params._meta["io.modelcontextprotocol/clientCapabilities"].elicitation.form == {}) and
    (map(.request | select(.method == "tools/call")) | .[0] as $initial | .[1] as $retry |
      $initial.id != $retry.id and $initial.params.arguments == $retry.params.arguments and
      $retry.params.requestState == ("fixture-" + ($initial.id | tostring)))' \
    "$root/peer/mcp_requests.jsonl" >/dev/null
fi

plan '{"mcp":{"forms":{"elicitation":{"mode":"url","message":"Visit this destination",
       "url":"https://operator.example/review","elicitationId":"external"}}},
       "plan":[{"tool":"mcp_5_forms_echo","arguments":{"text":"url review"}},"URL declined"]}'
send 'Check a URL invocation\r'
review 'Allow this MCP tool call?'
send 'x'
review 'Visit this destination'
expect 'Destination: operator.example'
expect 'https://operator.example/review'
send 'lx'
expect 'URL declined'
expect 'Worked for'
decision decline
tool_calls 2
if [[ "$revision" == 2026-07-28 ]]; then
  plan '{"mcp":{"forms":{"elicitation":{"message":"Approve the raw payload",
         "requestedSchema":{"type":"object","properties":{}}}}},
         "plan":[{"tool":"mcp_5_forms_raw","arguments":"Raw text\nsecond line"},"Raw review finished"]}'
  send 'Check a raw invocation\r'
  review 'Allow this MCP tool call?'
  expect 'second line'
  send 'x'
  review 'Approve the raw payload'
  send 'x'
  expect 'Raw review finished'
  expect 'Worked for'
  jq -es '(map(.request | select(.method == "tools/call" and .params.name == "raw"))) as $calls |
    ($calls | length) == 2 and
    $calls[0].params.arguments == {payload:"Raw text\nsecond line"} and
    $calls[0].params.arguments == $calls[1].params.arguments and
    $calls[0].id != $calls[1].id and
    $calls[1].params.requestState == ("fixture-" + ($calls[0].id | tostring)) and
    $calls[1].params.inputResponses.approval == {action:"accept",content:{}}' \
    "$root/peer/mcp_requests.jsonl" >/dev/null
fi
terminal_close
