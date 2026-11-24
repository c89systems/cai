#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start
base+=(--utc)
no_result_stamp() {
  awk '/^\* [0-9]{6}Z (MCP|Failed)/ {body=1; seen++; next}
       body && NF {if ($0 ~ /^  [0-9]{6}Z$/) exit 1; body=0}
       END {if (!seen) exit 1}' "$1"
}
base+=(--mcp)
base+=(--terminal)
mkdir -p "$root/config/cai"
printf '[mcp.alpha]\neager = true\nendpoint = %s/mcp/alpha\n' "${endpoint%/v1}" >"$root/config/cai/config.ini"
terminal_start -N
plan '{"mcp":{"alpha":{"call_result":{"content":[{"type":"text","text":"## Remote report\n\n**Rich MCP text**"}]}}},"plan":[{"tool":"read_file","arguments":{"path":"missing.file"}},{"tool":"mcp_5_alpha_echo","arguments":{"text":"report"}},"MARKDOWN TURN DONE"]}'
prompt 'exercise tool rendering' 'MARKDOWN TURN DONE'
contains "$term/text" '* Failed read_file'
contains "$term/text" '* MCP mcp_5_alpha_echo'
contains "$term/text" 'Rich MCP text'
absent "$term/text" '**Rich MCP text**'
absent "$term/text" '"content"'
plan '{"plan":[{"tool":"exec_command","arguments":{"cmd":"printf forbidden","workdir":"/"}},{"tool":"write_stdin","arguments":{"session_id":"missing"}},{"tool":"exec_command","arguments":{"cmd":"printf raw-command-output"}},"COMMAND DIAGNOSTICS DONE"]}'
prompt 'exercise runner failures and real command output' 'COMMAND DIAGNOSTICS DONE'
contains "$term/text" '* Could not start printf forbidden'
contains "$term/text" '> terminal workdir must resolve below workspace root'
contains "$term/text" '* Failed write_stdin'
contains "$term/text" '> write_stdin session_id'
contains "$term/text" 'raw-command-output'
absent "$term/text" '> raw-command-output'
plan '{"mcp":{"alpha":{"call_result":{"isError":true,"content":[{"type":"text","text":"Server **literal** failure"}]}}},"plan":[{"tool":"mcp_5_alpha_echo","arguments":{"text":"fail"}},"FAILURE TURN DONE"]}'
prompt 'exercise MCP failure' 'FAILURE TURN DONE'
contains "$term/text" '* MCP failed mcp_5_alpha_echo'
contains "$term/text" '> Server **literal** failure'
no_result_stamp "$term/feed"
grep -Eq '^  [0-9]{6}Z$' "$term/feed" # Assistant messages still have DTGs.
id=$(current_session_id)
terminal_close
before=$(requests)
terminal_start --resume "$id"
expect 'Session resumed.'
contains "$term/text" '* Failed read_file'
contains "$term/text" '* MCP mcp_5_alpha_echo'
contains "$term/text" 'Rich MCP text'
absent "$term/text" '**Rich MCP text**'
contains "$term/text" '> Server **literal** failure'
contains "$term/text" '* Could not start printf forbidden'
contains "$term/text" '> terminal workdir must resolve below workspace root'
contains "$term/text" '> write_stdin session_id'
contains "$term/text" 'raw-command-output'
absent "$term/text" '> raw-command-output'
absent "$term/text" '"content"'
no_result_stamp "$term/text"
grep -Eq '^  [0-9]{6}Z$' "$term/text"
terminal_close
[[ $(requests) == "$before" ]]
