#!/usr/bin/env bash
cli_fixture_parent=$(realpath "$(dirname "$0")/../build")
source "$(dirname "$0")/cli_test_common.sh"
peer_start
server_pid= browser_pid=
finish() {
  local result=$?
  if [[ -n "$browser_pid" ]]; then
    kill "$browser_pid" 2>/dev/null || true
    wait "$browser_pid" 2>/dev/null || true
  fi
  if [[ -n "$server_pid" ]]; then
    kill -TERM "$server_pid" 2>/dev/null || true
    wait "$server_pid" 2>/dev/null || true
  fi
  if [[ "$result" != 0 ]]; then
    for file in server.log browser.jsonl; do
      tail -30 "$root/$file" >&2 || true
    done
  fi
  cleanup "$result"
}
trap finish EXIT
export LOG_LEVEL=info
base+=(--runtime-dir "$root/run")
run --web
bad
contains "$root/stderr" 'require --headless'
run -x --web-port 65536
bad
contains "$root/stderr" 'requires 0..65535'
plan '{"plan":["BROWSER_ANSWER","MUST_NOT_REPEAT"]}'
"${base[@]}" -x --web -N </dev/null >"$root/server.out" 2>"$root/server.log" &
server_pid=$!
wait_for has "$root/server.log" '"event":"web_ready"'
url=$(jq -er 'select(.event == "web_ready") | .url' "$root/server.log")
[[ "$url" == http://127.0.0.1:* ]]
curl -fsS "$url" >"$root/index"
contains "$root/index" './softline.js'
curl -fsS "${url}config.json" >"$root/web-config"
json "$root/web-config" '.title == "CAI"'
curl -fsS "${url}softline.js" >"$root/softline.js"
contains "$root/softline.js" 'new WebSocket'
[[ $(curl -sS -o /dev/null -w '%{http_code}' -H 'Host: other.example' "$url") == 403 ]]
python="${CAI_TEST_PYTHON:-python3}"
"$python" "$support/fixtures/websocket_peer.py" "$url" 'http://other.example' </dev/null >"$root/denied"
json "$root/denied" '.http_status == 403'

browser_start() {
  mkfifo "$root/browser-input"
  exec 8<>"$root/browser-input"
  rm "$root/browser-input"
  "$python" "$support/fixtures/websocket_peer.py" "$url" <&8 >"$root/browser.jsonl" &
  browser_pid=$!
  wait_for browser_sees 'any(.[]; .type == "prompt_state" and .disabled == "0")'
}
browser_close() {
  printf '\n' >&8
  wait "$browser_pid"
  browser_pid=
  exec 8>&-
}
browser_sees() {
  jq -se "$1" "$root/browser.jsonl" >/dev/null 2>&1
}
web_closed() {
  ! curl -fsS --max-time 1 "$1" >/dev/null 2>&1
}
terminal_start
send '/webui\r'
expect "Web UI is running at $url"
browser_start
browser_sees 'any(.[]; .http_status == 101) and any(.[]; .type == "session" and .disable_auto_resend == "1")'
wait_for browser_sees 'any(.[]; .type == "status" and (.text | startswith("Observing")))'
printf '%s\n' 'action=send&text=%2Fwebui&request=status&request_seq=1' >&8
wait_for browser_sees 'any(.[]; .type == "delta" and .role == "note" and ((.data | @base64d) | startswith("Web UI is running at ")))'
printf '%s\n' 'action=send&text=%2Fwebui+off&request=observer&request_seq=2' >&8
wait_for browser_sees 'any(.[]; .type == "error" and .request == "observer")'
curl -fsS "$url" >/dev/null
[[ $(requests) == 0 ]]
printf '%s\n' 'action=send&text=%2Ftakeover&request=takeover&request_seq=3' >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "takeover")'
send='action=send&text=Browser+prompt&request=first&request_seq=4'
printf '%s\n' "$send" >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "first")'
wait_for browser_sees 'any(.[]; .type == "delta" and .role == "assistant" and (.data | @base64d) == "BROWSER_ANSWER")'
wait_for has "$term/feed" 'BROWSER_ANSWER'
printf '%s\n' "$send" >&8
browser_close
browser_start
wait_for browser_sees 'any(.[]; .type == "delta" and .role == "assistant" and (.data | @base64d) == "BROWSER_ANSWER")'
[[ $(requests) == 1 ]]

# The web listener can stop while a provider response is held open.
send '/takeover\r'
wait_for browser_sees 'any(.[]; .type == "status" and (.text | startswith("Observing")))'
plan '{"plan":[{"pause":true,"pause_text":"WEBUI_TURN_IN_FLIGHT\n\n","text":"TURN_FINISHED"}]}'
send 'Continue while closing the browser gateway\r'
expect 'WEBUI_TURN_IN_FLIGHT'
send '/webui off\r'
expect 'Web UI is off.'
wait "$browser_pid"
browser_pid=
exec 8>&-
web_closed "$url"
send '/webui off\r'
expect 'Web UI is off.'
release
expect 'TURN_FINISHED'
[[ $(requests) == 2 ]]

send '/webui now\r'
expect 'Usage: /webui [on|off]'
send '/webui on\r'
expect 'Web UI is running at'
url=$(sed -nE 's/.*Web UI is running at (http:\/\/127\.0\.0\.1:[0-9]+\/).*/\1/p' "$term/feed" | tail -1)
curl -fsS "$url" >/dev/null
send '/webui on\r'
expect "Web UI is running at $url"
browser_start
terminal_close
run -X
ok
wait "$server_pid"
server_pid=
wait "$browser_pid"
browser_pid=
exec 8>&-
[[ ! -s "$root/server.out" ]]
web_closed "$url"

# An occupied fixed port fails cleanly and releases its workspace endpoint.
# Reopening the same workspace in the next check must work immediately.
run -x --web-port "$(cat "$root/peer/port")"
bad
jq -se 'any(.[]; .operation == "controller event" and (.msg | test("Address (already )?in use")))' "$root/stderr" >/dev/null

# Plain interactive cai launches the same service from its quiet owner.
terminal_start
send '/webui\r'
expect 'Web UI is off.'
send '/webui on\r'
expect 'Web UI is running at'
url=$(sed -nE 's/.*Web UI is running at (http:\/\/127\.0\.0\.1:[0-9]+\/).*/\1/p' "$term/feed" | tail -1)
curl -fsS "$url" >/dev/null
browser_start
printf '%s\n' 'action=send&text=%2Ftakeover&request=takeover&request_seq=1' >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "takeover")'
printf '%s\n' 'action=send&text=%2Fwebui+off&request=stop&request_seq=2' >&8
expect 'Web UI is off.'
wait "$browser_pid"
browser_pid=
exec 8>&-
web_closed "$url"
send '/webui\r'
expect 'Web UI is off.'
send '/takeover\r'
expect 'Ready. Send /help for usage.'
send '/webui on\r'
expect 'Web UI is running at'
url=$(sed -nE 's/.*Web UI is running at (http:\/\/127\.0\.0\.1:[0-9]+\/).*/\1/p' "$term/feed" | tail -1)
terminal_close
wait_for web_closed "$url"
[[ $(requests) == 2 ]]
