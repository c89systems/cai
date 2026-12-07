#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
standalone=$(realpath "$1")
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
  local agent=$1 kind=$2 url authorize state nonce
  shift 2
  # With no --use or --provider, login follows the workspace's active session.
  : >"$root/login-out"
  "$cli" "$@" --login --yes >"$root/login-out" 2>"$root/login-err" & login_pid=$!
  wait_for has "$root/login-out" 'Waiting for OAuth callback'
  contains "$root/login-out" "Signing in for agent '$agent' using Sign in with ChatGPT."
  url=$(sed -n 's/^Waiting for OAuth callback on //p' "$root/login-out")
  authorize=$(sed -n "s|^$CAI_TEST_SIWC_ISSUER/||p" "$root/login-out")
  state=${authorize#*'&state='}; state=${state%%&*}
  nonce=${authorize#*'&nonce='}; nonce=${nonce%%&*}
  [[ $(curl -s -o /dev/null -w '%{http_code}' \
    "$url?code=$kind:$nonce&state=$state&client_id=oaiapp_fixture") == 200 ]]
  wait "$login_pid"
  login_pid=
}

login switcher valid
prompt 'Continue under SIWC' 'SIWC OK'
jq -se '
  length == 3 and last.authorization == "Bearer fixture-access"
  and (last.body | has("previous_response_id") or has("conversation") | not)
  and (last.body.input | tostring
       | contains("Original user prompt")
         and contains("Original backend reply")
         and contains("Retained file tool output")
         and contains("call_switch_fixture")
         and (contains("private-reasoning-marker") or contains("opaque-attachment")
              or contains("msg_switch_fixture")
              or contains("fc_switch_fixture") or contains("rs_switch_fixture") | not))' \
  "$root/responses.jsonl" >/dev/null

login switcher replaced
printf 'Bearer fixture-access' >"$root/reject-bearer"
prompt 'Use updated login' 'SIWC OK'
jq -se 'length == 5 and .[3].authorization == "Bearer fixture-access"
  and last.authorization == "Bearer replacement-access" and .[3].body == last.body' \
  "$root/responses.jsonl" >/dev/null
jq -se 'length == 2 and all(.[]; .grant_type == "authorization_code")' \
  "$root/grants.jsonl" >/dev/null
terminal_close

reopen_without_approval() {
  local provider=$1
  shift
  terminal_start "$@"
  send '/p\r'
  expect "Provider $provider is active."
  terminal_close
  absent "$term/text" 'Alt+A review'
  absent "$term/text" 'Alt+A to review provider change'
}

base[0]=$standalone
reopen_without_approval siwc
base[0]=$cli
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

# A login for a different provider must work from a closed workspace.
# The follow-up startup changes the same saved session, without a /provider
# command or a new conversation, and carries only portable history.
mkdir "$root/cold-work"
cd "$root/cold-work"
"$cli" --build "$root/cold-switcher" --use switcher
printf '\n[client]\napi_key = "fixture-switch-key"\n' >>"$root/cold-switcher/config.ini"
"$cli" --make "$root/cold-switcher"
printf 'Cold workspace tool result\n' >retained.txt
run --use cold-switcher -Nni 'Cold workspace prompt'; ok
cold_id=$(current_session_id)
[[ -n "$cold_id" ]]
run -p siwc --yes -ni 'Do not convert without a login'; bad
contains "$root/stderr" "Agent 'cold-switcher' has no SIWC login"
login cold-switcher replaced -p siwc
run -p siwc -ni 'Requires approval'; bad
contains "$root/stderr" 'Provider change requires terminal approval or --yes'

open_startup_approval() {
  local unreplayed=${2:-Cold workspace prompt}
  wait_for has "$term/text" 'Alt+A to review provider change before replay.'
  absent "$term/feed" "$unreplayed"
  send '\033a'
  expect "$1"
  expect 'Continuation IDs'
  absent "$term/feed" "$unreplayed"
}

decline_startup() {
  send 'x'
  wait_for test -s "$term/status"
  wait "$terminal_pid"
  terminal_pid=
  [[ $(cat "$term/status") == 0 ]]
  absent "$term/feed" 'Cold workspace prompt'
  exec 7>&-
  exec {terminal_event_fd}>&-
  terminal_events=
  unset CAI_TEST_TERMINAL_EVENT_FD
}

terminal_launch -p siwc
open_startup_approval 'Switch from custom to siwc?'
decline_startup
[[ $(current_session_id) == "$cold_id" ]]
terminal_start
base[0]=$standalone
run -p berget --yes -ni 'Do not silently attach to the old provider'; bad
contains "$root/stderr" 'Workspace is already running. Use /provider'
base[0]=$cli
send '/p\r'
expect 'Provider custom is active.'
terminal_close
terminal_launch -p siwc -m fixture-model
open_startup_approval 'Switch from custom to siwc?'
send 'lx'
wait_for has "$term/text" 'Send /help for usage.'
contains "$term/feed" 'Cold workspace prompt'
send '/p\r'
expect 'Provider siwc is active.'
prompt 'Cold startup continuation' 'SIWC OK'
terminal_close
[[ $(current_session_id) == "$cold_id" ]]

jq -se '
  last.authorization == "Bearer replacement-access"
  and last.body.model == "fixture-model"
  and (last.body | has("previous_response_id") or has("conversation") | not)
  and (last.body.input | tostring | contains("Cold workspace prompt")
       and contains("Cold workspace tool result") and contains("Original backend reply")
       and (contains("private-reasoning-marker") or contains("opaque-attachment")
            or contains("msg_switch_fixture")
            or contains("fc_switch_fixture") or contains("rs_switch_fixture") | not))' \
  "$root/responses.jsonl" >/dev/null
base[0]=$standalone
reopen_without_approval siwc
reopen_without_approval siwc -p siwc
base[0]=$cli
run -R "$cold_id" -ni 'Resume cold conversion'; ok
contains "$root/stdout" 'SIWC OK'
[[ $(current_session_id) == "$cold_id" ]]

run -R "$cold_id" -p berget --yes -ni 'Approved noninteractive conversion'; ok
contains "$root/stdout" 'Berget OK'
jq -se 'last.authorization == "Bearer fixture-berget-key"
  and (last.body.messages | tostring | contains("Cold startup continuation"))' \
  "$root/chat.jsonl" >/dev/null
[[ $(current_session_id) == "$cold_id" ]]

base[0]=$standalone
terminal_launch -p custom
wait_for has "$term/text" 'Welcome to CAI.'
open_startup_approval 'Switch from berget to custom?'
decline_startup
[[ $(current_session_id) == "$cold_id" ]]
terminal_launch -p custom
wait_for has "$term/text" 'Welcome to CAI.'
open_startup_approval 'Switch from berget to custom?'
send 'lx'
wait_for has "$term/text" 'Send /help for usage.'
contains "$term/feed" 'Cold workspace prompt'
send '/p\r'
expect 'Provider custom is active.'
prompt 'Continue under the configured backend' 'Original backend reply'
terminal_close
[[ $(current_session_id) == "$cold_id" ]]
jq -se 'last.authorization == "Bearer fixture-switch-key"
  and (last.body.input | tostring | contains("Approved noninteractive conversion"))
  and (last.body | has("previous_response_id") or has("conversation") | not)' \
  "$root/responses.jsonl" >/dev/null
reopen_without_approval custom

# Reopen with the standalone entry point after a ChatGPT to SIWC conversion.
mkdir "$root/chatgpt-work"
cd "$root/chatgpt-work"
"$standalone" --build "$root/chatgpt-agent"
printf '[client]\nprovider = chatgpt\n' >"$root/chatgpt-agent/config.ini"
printf '%s\n' '{"auth_mode":"chatgpt","tokens":{"access_token":"eyJhbGciOiJub25lIn0.eyJleHAiOjQxMDI0NDQ4MDB9.fixture","refresh_token":"codex-refresh-fixture","account_id":"codex-account"}}' >"$root/chatgpt-auth.json"
"$standalone" --make "$root/chatgpt-agent" --from-auth-json "$root/chatgpt-auth.json"
run --use chatgpt-agent -Nni 'ChatGPT before changing providers'; ok
login chatgpt-agent replaced -p siwc
terminal_launch -p siwc
open_startup_approval 'Switch from chatgpt to siwc?' 'ChatGPT before changing providers'
send 'lx'
wait_for has "$term/text" 'Send /help for usage.'
prompt 'First prompt under SIWC' 'SIWC OK'
terminal_close
reopen_without_approval siwc
contains "$term/feed" 'ChatGPT before changing providers'
contains "$term/feed" 'First prompt under SIWC'
