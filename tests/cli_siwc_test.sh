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
  local url authorize state nonce
  "$cli" --use coder --login >"$root/stdout" 2>"$root/stderr" & terminal_pid=$!
  wait_for has "$root/stdout" 'Waiting for OAuth callback'
  url=$(sed -n 's/^Waiting for OAuth callback on //p' "$root/stdout")
  authorize=$(sed -n "s|^$CAI_TEST_SIWC_ISSUER/||p" "$root/stdout")
  [[ "$authorize" == *"&client_id=$1&"* || "$authorize" == *"?client_id=$1&"* ]]
  state=${authorize#*'&state='}; state=${state%%&*}
  nonce=${authorize#*'&nonce='}; nonce=${nonce%%&*}
  [[ -n "$state" && "$state" != "$authorize" ]]
  [[ -n "$nonce" && "$nonce" != "$authorize" ]]
  [[ $(curl -s -o /dev/null -w '%{http_code}' \
    "$url?code=valid:$nonce&state=$state$2") == 200 ]]
  wait "$terminal_pid"
  terminal_pid=
  contains "$root/stdout" 'Signed in. Start CAI again.'
}

login dynamic_agent_client '&client_id=oaiapp_fixture'
[[ -s "$XDG_STATE_HOME/cai/siwc/coder.json" ]]
[[ ! -e "$XDG_STATE_HOME/cai/siwc/default.json" ]]
run -ni 'first prompt'; ok
contains "$root/stdout" 'SIWC OK'
jq -se 'length == 1 and .[0].authorization == "Bearer fixture-access"
  and .[0].body.model == "fixture-model"' "$root/responses.jsonl" >/dev/null

login oaiapp_fixture ''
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
mv "$XDG_STATE_HOME/cai/siwc/coder.json" "$root/coder-login.json"
base=("$cli" --no-terminal --no-mcp)
run -ni 'resume without the named agent login'; bad
contains "$root/stderr" "Agent 'coder' has no SIWC login. Run cai --use coder --login"
run --use default -Nni 'start with the default agent'; bad
contains "$root/stderr" 'selected agent has no native credentials'
jq -se 'length == 2' "$root/responses.jsonl" >/dev/null
