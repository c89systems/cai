#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start
cat >"$root/forms.ini" <<INI
[mcp.forms]
endpoint = "${endpoint%/v1}/mcp/forms"
eager = true
require_tool_approval = true
approval_timeout_ms = 5000
timeout_ms = 600
INI
base+=(--mcp --config "$root/forms.ini")
tool_calls() {
  jq -es --argjson count "$1" 'map(select(.request.method == "tools/call")) | length == $count' \
    "$root/peer/mcp_requests.jsonl" >/dev/null
}
decision() {
  jq -es --arg action "$1" 'any(.[]; .request.id | type == "string") and
    any(.[]; .request.result.action? == $action and (.request.result.content? == {}))' \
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
jq -es 'any(.[]; .request.method == "initialize" and .request.params.capabilities.elicitation.form == {})' \
  "$root/peer/mcp_requests.jsonl" >/dev/null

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
jq -es 'any(.[]; .request.result? == {action:"decline"})' \
  "$root/peer/mcp_requests.jsonl" >/dev/null
tool_calls 2
terminal_close
