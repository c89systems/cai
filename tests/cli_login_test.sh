#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
mkdir "$root/bin"
printf '#!/bin/sh\nexit 0\n' >"$root/bin/xdg-open"
chmod 700 "$root/bin/xdg-open"
cp "$root/bin/xdg-open" "$root/bin/open"
export PATH="$root/bin:$PATH"
base=("$cli" --provider chatgpt --login)
for level in warn debug; do
  export LOG_LEVEL="$level" XDG_STATE_HOME="$root/state-$level"
  "${base[@]}" >"$root/stdout" 2>"$root/stderr" & peer_pid=$!
  wait_for has "$root/stdout" 'Waiting for OAuth callback'
  url=$(grep -o 'http://localhost:[0-9]*/auth/callback' "$root/stdout")
  contains "$root/stdout" "Signing in for agent 'default' using Codex-compatible ChatGPT."
  contains "$root/stdout" 'Open this URL to authenticate:'
  [[ $(curl -s -o /dev/null -w '%{http_code}' "${url%/auth/callback}/wrong") == 404 ]]
  [[ $(curl -s -o /dev/null -w '%{http_code}' "$url?error=access_denied") == 400 ]]
  rc=0; wait "$peer_pid" || rc=$?; [[ "$rc" == 1 ]]
  peer_pid=
  jq -se 'any(.[]; .lvl == "error")' "$root/stderr" >/dev/null
  if [[ "$level" == warn ]]; then jq -se 'all(.[]; .lvl == "warn" or .lvl == "error" or .lvl == "fatal" or .lvl == "panic")' "$root/stderr" >/dev/null
  else jq -se 'any(.[]; .lvl == "info" and .msg == "Waiting for OAuth callback")' "$root/stderr" >/dev/null; fi
  [[ ! -e "$XDG_STATE_HOME/cai/auth.json" ]]
done

export XDG_STATE_HOME="$root/state-siwc" LOG_LEVEL=warn
siwc_login() {
  local url authorize state rc=0
  "$cli" "$@" --login >"$root/stdout" 2>"$root/stderr" & peer_pid=$!
  wait_for has "$root/stdout" 'Waiting for OAuth callback'
  contains "$root/stdout" "Signing in for agent '${expected_agent:-default}' using Sign in with ChatGPT."
  url=$(sed -n 's/^Waiting for OAuth callback on //p' "$root/stdout")
  authorize=$(sed -n '/^https:/p' "$root/stdout")
  [[ "$url" == http://127.0.0.1:*/auth/callback ]]
  [[ "$authorize" == https://auth.openai.com/api/accounts/authorize\?* ]]
  [[ "$authorize" == *'client_id=dynamic_agent_client'* ]]
  state=${authorize#*'&state='}
  state=${state%%&*}
  [[ -n "$state" && "$state" != "$authorize" ]]
  [[ $(curl -s -o /dev/null -w '%{http_code}' "$url?error=access_denied&state=wrong") == 400 ]]
  [[ $(curl -s -o /dev/null -w '%{http_code}' "$url?error=access_denied&state=$state") == 400 ]]
  wait "$peer_pid" || rc=$?
  peer_pid=
  [[ "$rc" == 1 ]]
  [[ ! -e "$XDG_STATE_HOME/cai/siwc" ]]
  host_id=${authorize#*'&ext_agent_host_id='}
  host_id=${host_id%%&*}
  [[ "$host_id" =~ ^urn%3Auuid%3A[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$ ]]
}
cd "$work"
siwc_login
installation=$host_id
"$cli" --build "$root/another"
"$cli" --make "$root/another"
expected_agent=another siwc_login --use another
[[ "$installation" == "$host_id" ]]
mkdir -p "$XDG_CONFIG_HOME/cai"
mkdir -m 700 "$root/alternate"
cat >"$XDG_CONFIG_HOME/cai/config.ini" <<INI
[store.alternate]
endpoint = "pouch://$root/alternate/pouch"
key_file = "$root/alternate/pouch.key"
INI
"$cli" --agents-store alternate --make "$root/another"
expected_agent=another siwc_login --agents-store alternate --use another
[[ "$installation" == "$host_id" ]]

# Follow the startup diagnostic with the same agent and a retained Codex path.
export XDG_STATE_HOME="$root/state-siwc-configured"
mkdir -p "$XDG_CONFIG_HOME/cai"
printf '[client]\nprovider = chatgpt\n' >"$XDG_CONFIG_HOME/cai/config.ini"
printf '%s\n' 'existing Codex credential file' >"$root/codex.json"
cp "$root/codex.json" "$root/codex-before.json"
"$cli" --build "$root/default"
printf '[client]\n#provider = "chatgpt"\n[paths]\nauth_json = %s\n' "$root/codex.json" >"$root/default/config.ini"
"$cli" --make "$root/default" --yes

base=("$cli")
terminal_launch
wait_for test -s "$term/status"
rc=0; wait "$terminal_pid" || rc=$?
terminal_pid=
[[ "$rc" != 0 ]]
contains "$term/stderr" "Agent 'default' has no SIWC login. Run cai --login"
absent "$term/feed" 'Welcome to CAI'
exec 7>&-
exec {terminal_event_fd}>&-
terminal_events=
unset CAI_TEST_TERMINAL_EVENT_FD

printf '\n[ui]\ntemporary = true\n' >>"$XDG_CONFIG_HOME/cai/config.ini"
siwc_login
[[ "$installation" != "$host_id" ]]
cmp "$root/codex-before.json" "$root/codex.json"

base=("$cli" --login)
run --new; bad
contains "$root/stderr" '--login cannot be combined with --new'
run --temp; bad
contains "$root/stderr" '--login cannot be combined with --temp'
run --auth-json "$root/codex.json"; bad
contains "$root/stderr" '--login cannot be combined with --auth-json'
run --provider openai; bad
contains "$root/stderr" '--login requires the siwc or chatgpt provider'

# Activating the commented provider in the stored agent changes bare login.
cat >"$root/bin/enable-chatgpt" <<'SH'
#!/bin/sh
set -eu
sed 's/^# provider = "siwc"$/provider = "chatgpt"/' "$1" >"$1.next"
grep -Fxq 'provider = "chatgpt"' "$1.next"
cat "$1.next" >"$1"
rm "$1.next"
SH
chmod 700 "$root/bin/enable-chatgpt"
VISUAL="$root/bin/enable-chatgpt" "$cli" --edit-agent default --no-temp
"$cli" --login >"$root/stdout" 2>"$root/stderr" & peer_pid=$!
wait_for has "$root/stdout" 'Waiting for OAuth callback'
url=$(sed -n 's/^Waiting for OAuth callback on //p' "$root/stdout")
[[ "$url" == http://localhost:*/auth/callback ]]
[[ $(curl -s -o /dev/null -w '%{http_code}' "$url?error=access_denied") == 400 ]]
rc=0; wait "$peer_pid" || rc=$?; [[ "$rc" == 1 ]]
peer_pid=
cmp "$root/codex-before.json" "$root/codex.json"

# Stored refresh expiry is checked without refreshing or opening a browser.
base=("$cli" --login --no-temp)
access="e30.eyJleHAiOjQxMDI0NDQ4MDB9.fixture"
write_login() {
  jq -n --arg access "$access" --arg refresh "$1" \
    '{auth_mode:"chatgpt",tokens:{access_token:$access,refresh_token:$refresh}}' \
    >"$root/codex.json"
}
write_login "$access"
printf 'yes\n' >"$root/login-input"
run <"$root/login-input"; ok
contains "$root/stdout" "Keeping the Codex-compatible ChatGPT login for agent 'default'."
absent "$root/stdout" 'Waiting for OAuth callback'

terminal_launch
wait_for has "$term/text" '[y/N]'
printf 'y\r' >&7
wait_for has "$term/text" 'Waiting for OAuth callback'
url=$(grep -o 'http://localhost:[0-9]*/auth/callback' "$term/text" | tail -1)
[[ $(curl -s -o /dev/null -w '%{http_code}' "$url?error=access_denied") == 400 ]]
wait_for test -s "$term/status"
rc=0; wait "$terminal_pid" || rc=$?
terminal_pid=
[[ "$rc" == 1 ]]
exec 7>&-
exec {terminal_event_fd}>&-
terminal_events=
unset CAI_TEST_TERMINAL_EVENT_FD

write_login "e30.eyJleHAiOjF9.fixture"
"${base[@]}" >"$root/stdout" 2>"$root/stderr" & peer_pid=$!
wait_for has "$root/stdout" 'Waiting for OAuth callback'
url=$(sed -n 's/^Waiting for OAuth callback on //p' "$root/stdout")
[[ $(curl -s -o /dev/null -w '%{http_code}' "$url?error=access_denied") == 400 ]]
rc=0; wait "$peer_pid" || rc=$?
peer_pid=
[[ "$rc" == 1 ]]
absent "$root/stdout" 'Keeping the'
