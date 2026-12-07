#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
login_pid=
finish_switch() {
  local result=$?
  if [[ -n "$login_pid" ]]; then
    kill "$login_pid" 2>/dev/null || :
    wait "$login_pid" 2>/dev/null || :
  fi
  cleanup "$result"
}
trap finish_switch EXIT
mkdir "$root/bin"
printf '#!/bin/sh\nexit 0\n' >"$root/bin/xdg-open"
chmod 700 "$root/bin/xdg-open"
cp "$root/bin/xdg-open" "$root/bin/open"
export PATH="$root/bin:$PATH"
"${CAI_TEST_PYTHON:-python3}" "$support/fixtures/siwc_peer.py" "$root" >"$root/peer.log" 2>&1 & peer_pid=$!
wait_for test -s "$root/issuer"
export CAI_TEST_SIWC_ISSUER=$(cat "$root/issuer")
export CAI_TEST_BERGET_BASE_URL="$CAI_TEST_SIWC_ISSUER/v1"
export BERGET_API_KEY=fixture-berget-key

cd "$work"
base=("$cli" --no-terminal --no-mcp --no-image-generation)
"$cli" --build "$root/switcher"
cat >>"$root/switcher/config.ini" <<INI
[client]
provider = custom
base_url = "$CAI_TEST_SIWC_ISSUER/v1"
api_key = "fixture-switch-key"

[agent]
model = "fixture-source-model"
INI
"$cli" --make "$root/switcher"
printf 'Retained file tool output\n' >retained.txt
run --use switcher -Nni 'Original user prompt'; ok
id=$(current_session_id)
[[ -n "$id" ]]
jq -se 'length == 2 and (last.body.input | tostring | contains("Retained file tool output"))' "$root/responses.jsonl" >/dev/null

terminal_start
send '/p\r'
expect 'Provider custom is active.'
expect 'Continuation IDs, encrypted reasoning'
send '/p unavailable\r'
expect 'Use /provider'
send '/p custom\r'
expect 'already active'
send '/provider siwc\r'
expect 'Alt+A review'
send '\033a'
expect 'Switch from custom to siwc?'
expect 'Yes'
send 'x'
expect 'Provider kept.'
send '/provider openai\r'
expect 'Alt+A review'
send '\033a'
expect 'Switch from custom to openai?'
send '\033[Cx'
expect 'OPENAI_API_KEY is not configured'
send '/provider\r'
expect 'Provider custom is active.'
send '/provider siwc\r'
expect 'Alt+A review'
send '\033a'
expect 'Switch from custom to siwc?'
send '\033[Cx'
expect 'Provider siwc is active.'
expect 'cai --use switcher --provider siwc --login.'
send 'Attempt before login\r'
expect 'has no SIWC login'
jq -se 'length == 2' "$root/responses.jsonl" >/dev/null

login() {
  local kind=$1 url authorize state nonce
  # With no --use or --provider, login follows the workspace's active session.
  "$cli" --login --yes >"$root/login-out" 2>"$root/login-err" & login_pid=$!
  wait_for has "$root/login-out" 'Waiting for OAuth callback'
  contains "$root/login-out" "Signing in for agent 'switcher' using Sign in with ChatGPT."
  url=$(sed -n 's/^Waiting for OAuth callback on //p' "$root/login-out")
  authorize=$(sed -n "s|^$CAI_TEST_SIWC_ISSUER/||p" "$root/login-out")
  state=${authorize#*'&state='}; state=${state%%&*}
  nonce=${authorize#*'&nonce='}; nonce=${nonce%%&*}
  [[ $(curl -s -o /dev/null -w '%{http_code}' \
    "$url?code=$kind:$nonce&state=$state&client_id=oaiapp_fixture") == 200 ]]
  wait "$login_pid"
  login_pid=
}

login valid
prompt 'Continue under SIWC' 'SIWC OK'
jq -se '
  length == 3 and last.authorization == "Bearer fixture-access"
  and (last.body | has("previous_response_id") or has("conversation") | not)
  and (last.body.input | tostring
       | contains("Original user prompt")
         and contains("Original backend reply")
         and contains("Retained file tool output")
         and contains("call_switch_fixture")
         and (contains("private-reasoning-marker") or contains("msg_switch_fixture")
              or contains("fc_switch_fixture") or contains("rs_switch_fixture") | not))' \
  "$root/responses.jsonl" >/dev/null

login replaced
printf 'Bearer fixture-access' >"$root/reject-bearer"
prompt 'Use updated login' 'SIWC OK'
jq -se 'length == 5 and .[3].authorization == "Bearer fixture-access"
  and last.authorization == "Bearer replacement-access" and .[3].body == last.body' \
  "$root/responses.jsonl" >/dev/null
jq -se 'length == 2 and all(.[]; .grant_type == "authorization_code")' \
  "$root/grants.jsonl" >/dev/null
terminal_close

run -R "$id" -ni 'Resume with selected provider'; ok
contains "$root/stdout" 'SIWC OK'
[[ $(current_session_id) == "$id" ]]
jq -se 'length == 6 and last.authorization == "Bearer replacement-access"
  and (last.body.input | tostring | contains("Retained file tool output"))' \
  "$root/responses.jsonl" >/dev/null

terminal_start -R "$id"
send '/provider berget\r'
expect 'Alt+A review'
send '\033a'
expect 'Switch from siwc to berget?'
send 'lx'
expect 'Provider berget is active.'
prompt 'Continue under Chat Completions' 'Berget OK'
jq -se 'length == 1 and last.authorization == "Bearer fixture-berget-key"
  and (last.body.messages | any(.[]; .role == "tool"
    and .tool_call_id == "call_switch_fixture"
    and (.content | contains("Retained file tool output"))))
  and (last.body.messages | tostring | contains("Original backend reply")
    and contains("Continue under SIWC") and (contains("private-reasoning-marker") | not))' \
  "$root/chat.jsonl" >/dev/null
terminal_close
