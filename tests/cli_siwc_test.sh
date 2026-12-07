#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
mkdir "$root/bin"
printf '#!/bin/sh\nexit 0\n' >"$root/bin/xdg-open"
chmod 700 "$root/bin/xdg-open"
cp "$root/bin/xdg-open" "$root/bin/open"
export PATH="$root/bin:$PATH"
"${CAI_TEST_PYTHON:-python3}" "$support/fixtures/siwc_peer.py" "$root" >"$root/peer.log" 2>&1 & peer_pid=$!
wait_for test -s "$root/issuer"
export CAI_TEST_SIWC_ISSUER=$(cat "$root/issuer")

cd "$work"
"$cli" --build "$root/coder"
"$cli" --make "$root/coder"
base=("$cli" --use coder --no-terminal --no-mcp)
run -ni 'before login'; bad
contains "$root/stderr" "Agent 'coder' has no SIWC login. Run cai --use coder --login"

login() {
  local client=$1 issued=$2 url authorize state nonce
  shift 2
  "$cli" "$@" --login >"$root/stdout" 2>"$root/stderr" & terminal_pid=$!
  wait_for has "$root/stdout" 'Waiting for OAuth callback'
  contains "$root/stdout" "Signing in for agent 'coder' using Sign in with ChatGPT."
  url=$(sed -n 's/^Waiting for OAuth callback on //p' "$root/stdout")
  authorize=$(sed -n "s|^$CAI_TEST_SIWC_ISSUER/||p" "$root/stdout")
  [[ "$authorize" == *"&client_id=$client&"* || "$authorize" == *"?client_id=$client&"* ]]
  state=${authorize#*'&state='}; state=${state%%&*}
  nonce=${authorize#*'&nonce='}; nonce=${nonce%%&*}
  [[ -n "$state" && "$state" != "$authorize" ]]
  [[ -n "$nonce" && "$nonce" != "$authorize" ]]
  [[ $(curl -s -o /dev/null -w '%{http_code}' \
    "$url?code=${login_code:-valid}:$nonce&state=$state$issued") == 200 ]]
  wait "$terminal_pid"
  terminal_pid=
  contains "$root/stdout" "Signed in for agent 'coder'. Start CAI again."
}

login dynamic_agent_client '&client_id=oaiapp_fixture' -u coder
[[ -s "$XDG_STATE_HOME/cai/pouch" ]]
[[ -z $(find "$XDG_STATE_HOME/cai/siwc" -name '*.json' -print -quit) ]]
# A normal publication preserves the private SIWC slot.
"$cli" --make "$root/coder" --yes
run -ni 'first prompt'; ok
contains "$root/stdout" 'SIWC OK'
jq -se 'length == 1 and .[0].authorization == "Bearer fixture-access"
  and .[0].body.model == "fixture-model"' "$root/responses.jsonl" >/dev/null

cd "$root"
login oaiapp_fixture '' -C "$work"
cd "$work"
run -ni 'resume after signing in again'; ok
contains "$root/stdout" 'SIWC OK'
jq -se 'length == 2 and all(.[]; .client_id == "oaiapp_fixture"
  and .grant_type == "authorization_code")' "$root/grants.jsonl" >/dev/null
jq -se 'length == 2 and (.[1].body.input | tostring | contains("first prompt")
  and contains("resume after signing in again"))' "$root/responses.jsonl" >/dev/null

# Opening an existing workspace picks the session's named agent even after
# the stored default switches to the Codex-compatible provider.
"$cli" --build "$root/default"
printf '[client]\nprovider = chatgpt\n' >"$root/default/config.ini"
"$cli" --make "$root/default" --yes
base=("$cli" --no-terminal --no-mcp)
run --use default -Nni 'start with the default agent'; bad
contains "$root/stderr" 'selected agent has no native credentials'
jq -se 'length == 2' "$root/responses.jsonl" >/dev/null
login_code=short-lived login oaiapp_fixture ''
[[ -z $(find "$XDG_STATE_HOME/cai/siwc" -name '*.json' -print -quit) ]]
run -ni 'resume after workspace login'; ok
contains "$root/stdout" 'SIWC OK'
run -ni 'resume with refreshed login'; ok
contains "$root/stdout" 'SIWC OK'
jq -se 'length == 4 and .[3].grant_type == "refresh_token"
  and .[3].refresh_token == "fixture-refresh"' "$root/grants.jsonl" >/dev/null
jq -se 'length == 4 and all(.[2:][]; .authorization == "Bearer renewed-access")' \
  "$root/responses.jsonl" >/dev/null

"$cli" --include-credentials --dump-agent coder
absent "$work/coder/config.ini" 'rotated-refresh'
[[ -z $(grep -arlF -e fixture-refresh -e rotated-refresh -e renewed-access \
  "$XDG_STATE_HOME/cai" "$work/coder") ]]
