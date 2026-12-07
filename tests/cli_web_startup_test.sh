#!/usr/bin/env bash
cli_fixture_parent=$(realpath "$(dirname "$0")/../build")
source "$(dirname "$0")/cli_test_common.sh"
peer_start
base+=(--runtime-dir "$root/run")

owner_stopped() { ! compgen -G "$root/run/ws-*.sock" >/dev/null; }
web_stopped() { ! curl -fsS --max-time 1 "$1" >/dev/null 2>&1; }
finish() {
  local result=$?
  if ! owner_stopped; then
    run -X || true
  fi
  cleanup "$result"
}
trap finish EXIT

reject_web() {
  local label=$1 diagnostic=$2 code=0
  shift 2
  local rejected="$root/rejected-$label"
  mkdir "$rejected"
  env -u CAI_TEST_TERMINAL_EVENT_FD "$CAI_TERMINAL_PEER" "$rejected" 120 \
    "${base[@]}" "$@" </dev/null || code=$?
  [[ "$code" == 1 ]]
  has "$rejected/feed" "$diagnostic"
  absent "$rejected/feed" 'Send /help for usage.'
  [[ ! -s "$rejected/stderr" ]]
}

read_url() {
  send '/webui\r'
  expect 'Web UI is running at'
  url=$(sed -nE 's/.*Web UI is running at (http:\/\/127\.0\.0\.1:[0-9]+\/).*/\1/p' "$term/feed" | tail -1)
  curl -fsS "$url" >"$root/index"
  contains "$root/index" './softline.js'
}

# A quiet auto-started owner carries the option and leaves with the TUI.
terminal_start -w
read_url
port=${url%/}; port=${port##*:}
terminal_close
wait_for owner_stopped
wait_for web_stopped "$url"

# A new owner binds an explicitly requested port. A matching attachment can
# reuse it, and a mismatch leaves the running owner and listener intact.
terminal_start --web "$port" --persist
read_url
[[ "$url" == "http://127.0.0.1:$port/" ]]
terminal_close
reject_web port 'server.web_port' -w "$(cat "$root/peer/port")"
terminal_start -w "$port"
read_url
[[ "$url" == "http://127.0.0.1:$port/" ]]
send '/webui off\r'
expect 'Web UI is off.'
wait_for web_stopped "$url"
reject_web off 'server.web' --web
send '/webui on\r'
expect "Web UI is running at http://127.0.0.1:$port/"
curl -fsS "$url" >/dev/null
terminal_close
terminal_start --web 0
read_url
terminal_close
run -X; ok
wait_for owner_stopped
wait_for web_stopped "$url"

# Bind failure belongs to workspace startup and must release the owner socket.
reject_web occupied 'Workspace startup failed' --web "$(cat "$root/peer/port")"
rg -q 'Address (already )?in use' "$root/rejected-occupied/feed"
wait_for owner_stopped
terminal_start
send '/webui\r'
expect 'Web UI is off.'
expect 'Use /webui on to start, /webui off to stop, or /webui PORT'
reject_web disabled 'server.web' --web
for invalid in 0 65536 -1 8082extra '8082 8083'; do
  send "/webui $invalid\r"
  expect 'Usage: /webui [on|off|PORT]'
done
send "/webui $port\r"
expect "Web UI is running at http://127.0.0.1:$port/"
read_url
[[ "$url" == "http://127.0.0.1:$port/" ]]
occupied_port=$(cat "$root/peer/port")
send "/webui $occupied_port\r"
expect 'Use /webui off before changing ports.'
curl -fsS "$url" >/dev/null
send '/webui off\r'
expect 'Web UI is off.'
wait_for web_stopped "$url"
send "/webui $occupied_port\r"
expect 'in use'
send '/webui on\r'
expect "Web UI is running at http://127.0.0.1:$port/"
curl -fsS "$url" >/dev/null
terminal_close
wait_for owner_stopped
[[ $(requests) == 0 ]]
