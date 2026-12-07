#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
mkdir "$root/bin" "$root/tmp"
export TMPDIR="$root/tmp"
printf '#!/bin/sh\nexit 0\n' >"$root/bin/xdg-open"
chmod 700 "$root/bin/xdg-open"
cp "$root/bin/xdg-open" "$root/bin/open"
export PATH="$root/bin:$PATH"
"${CAI_TEST_PYTHON:-python3}" "$support/fixtures/siwc_peer.py" "$root" >"$root/peer.log" 2>&1 & peer_pid=$!
wait_for test -s "$root/issuer"
export CAI_TEST_SIWC_ISSUER=$(cat "$root/issuer")

cd "$work"
"$cli" --build "$root/coder"
cat >"$root/coder/config.ini" <<'INI'
[client]
api_key = "fixture-configured-provider-key"

[mcp.example]
endpoint = "http://127.0.0.1:1/mcp"
api_key = "fixture-configured-mcp-key"

[mcp.machine]
endpoint = "http://127.0.0.1:1/mcp"
oauth2_client_id = "fixture-configured-client-id"
oauth2_client_secret = "fixture-configured-client-secret"
INI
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

cat >"$root/bin/inspect-edit" <<'SH'
#!/bin/sh
set -eu
grep -qF 'fixture-configured-provider-key' "$1"
grep -qF 'fixture-configured-mcp-key' "$1"
grep -qF 'fixture-configured-client-id' "$1"
grep -qF 'fixture-configured-client-secret' "$1"
if grep -raF -e fixture-access -e fixture-refresh -e rotated-refresh -e renewed-access \
    "$(dirname "$1")"; then
  exit 1
fi
SH
chmod 700 "$root/bin/inspect-edit"
VISUAL="$root/bin/inspect-edit" "$cli" --include-credentials --edit-agent coder
"$cli" --include-credentials --dump-agent coder
for secret in provider-key mcp-key client-id client-secret; do
  contains "$work/coder/config.ini" "fixture-configured-$secret"
done
session=$(current_session_id)
"$cli" --export "$session" --export-out "$work/export"
[[ -s "$work/export.md" && -s "$work/export.jsonl" ]]

mkdir -p "$XDG_CONFIG_HOME/cai"
cat >>"$XDG_CONFIG_HOME/cai/config.ini" <<INI

[store.transfer]
endpoint = "pouch://$root/transfer/pouch"
key_file = "$root/transfer/pouch.key"

[store.remote]
endpoint = "http://127.0.0.1:1"

[store.incoming]
endpoint = "pouch://$root/incoming/pouch"
key_file = "$root/incoming/pouch.key"

[store.destination]
endpoint = "pouch://$root/destination/pouch"
key_file = "$root/destination/pouch.key"
INI
run --use coder --import-login transfer; bad
contains "$root/stderr" 'login transfer Pouch or its key is missing'
[[ ! -e "$root/transfer/pouch" ]]
run --use coder --export-login remote; bad
contains "$root/stderr" 'login transfer requires a local encrypted Pouch'
run --use coder --export-login transfer; ok
contains "$root/stdout" "Exported siwc login for agent 'coder'"
[[ -s "$root/transfer/pouch" && -s "$root/transfer/pouch.key" ]]
run --use coder --export-login transfer; bad
contains "$root/stderr" 'store already contains a login export'
run --use coder --export-login transfer --yes; ok
run --use coder --export-login transfer --import-login transfer; bad
run --use coder --export-login transfer --include-credentials; bad

mkdir -m 700 "$root/incoming"
cp -p "$root/transfer/pouch" "$root/transfer/pouch.key" "$root/incoming/"
"$cli" --build "$root/receiver"
printf '[client]\nprovider = siwc\n' >"$root/receiver/config.ini"
"$cli" --agents-store destination --make "$root/receiver"
run --agents-store destination --use receiver --provider chatgpt --import-login incoming; bad
contains "$root/stderr" 'store has no login export for the selected provider'
run --agents-store destination --use receiver --import-login incoming; ok
contains "$root/stdout" "Imported siwc login for agent 'receiver'"
run --agents-store destination --use receiver --import-login incoming; bad
contains "$root/stderr" 'selected agent already has a login'
run --agents-store destination --use receiver --import-login incoming --yes; ok
run --agents-store destination --use receiver -Nni 'use imported login'; ok
contains "$root/stdout" 'SIWC OK'
run --use coder -Nni 'source login remains usable'; ok
contains "$root/stdout" 'SIWC OK'
jq -se 'length == 4' "$root/grants.jsonl" >/dev/null
jq -se 'length == 6 and all(.[2:][]; .authorization == "Bearer renewed-access")' \
  "$root/responses.jsonl" >/dev/null

if grep -raqF -e fixture-access -e fixture-refresh -e rotated-refresh -e renewed-access \
    "$root/tmp" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$work" \
    "$root/transfer" "$root/incoming" "$root/destination"; then
  fail 'a managed login token appeared outside encrypted Pouch'
fi
