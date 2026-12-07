#!/usr/bin/env bash
cli_fixture_parent=$(realpath "$(dirname "$0")/../build")
source "$(dirname "$0")/cli_test_common.sh"
peer_start
server_pid= browser_pid= second_browser_pid= shell_pid=
finish() {
  local result=$?
  if [[ -n "$browser_pid" ]]; then
    kill "$browser_pid" 2>/dev/null || true
    wait "$browser_pid" 2>/dev/null || true
  fi
  if [[ -n "$second_browser_pid" ]]; then
    kill "$second_browser_pid" 2>/dev/null || true
    wait "$second_browser_pid" 2>/dev/null || true
  fi
  if [[ -n "$shell_pid" ]]; then
    kill "$shell_pid" 2>/dev/null || true
    wait "$shell_pid" 2>/dev/null || true
  fi
  if [[ -n "$server_pid" ]]; then
    kill -TERM "$server_pid" 2>/dev/null || true
    wait "$server_pid" 2>/dev/null || true
  fi
  if [[ "$result" != 0 ]]; then
    for file in server.log browser.jsonl shell.jsonl; do
      tail -30 "$root/$file" >&2 || true
    done
  fi
  cleanup "$result"
}
trap finish EXIT
export LOG_LEVEL=info
base+=(--runtime-dir "$root/run")
run --list --web
bad
contains "$root/stderr" '--web requires the TUI or --headless'
run -x --web 65536
bad
contains "$root/stderr" 'requires 0..65535'
run -x -w invalid
bad
contains "$root/stderr" 'requires 0..65535'
run -x --web-port 8000
bad
contains "$root/stderr" 'unknown option: --web-port'
plan '{"plan":[{"pause":true,"pause_text":"BROWSER_IN_FLIGHT\n\n","text":"BROWSER_ANSWER"},"EDITED_QUEUE_ANSWER","MUST_NOT_REPEAT"]}'
mkdir -p "$work/browser-files"
touch "$work/browser-files/example.txt"
ln -s "$root" "$work/outside"
mkdir -p "$root/config/cai"
printf '[ui]\ntype_settings = 0:9:0:q\n[server]\ntype_settings = 1:25:2:q\n' >"$root/config/cai/config.ini"
"${base[@]}" -xw -N --prompt-listener 0 --image-max-bytes 128 </dev/null >"$root/server.out" 2>"$root/server.log" &
server_pid=$!
wait_for has "$root/server.log" '"event":"web_ready"'
url=$(jq -er 'select(.event == "web_ready") | .url' "$root/server.log")
prompt=$(jq -er 'select(.event == "web_ready") | .prompt_listener' "$root/server.log")
[[ "$url" == http://127.0.0.1:* ]]
[[ "$prompt" == 127.0.0.1:* && "$prompt" != 127.0.0.1:0 ]]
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
"$python" "$support/fixtures/websocket_peer.py" "${url}terminal/events" </dev/null >"$root/no-shell"
json "$root/no-shell" '.http_status == 404'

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
tui_controls_workspace() {
  [[ -s "$term/message" ]] && ! has "$term/message" 'Observing workspace.'
}
browser_feed_has() {
  jq -j 'if .type == "delta" then .data | @base64d
         elif .type == "begin" then .label // "" else empty end' "$root/browser.jsonl" |
    grep -F -- "$1" >/dev/null
}
web_closed() {
  ! curl -fsS --max-time 1 "$1" >/dev/null 2>&1
}
terminal_start
send '/webui\r'
expect "Web UI is running at $url"
expect "Browser TCP prompt listener: $prompt"
send '/remotetypesettings\r'
expect 'Browser typing settings 1:25:2:q'
send '/typesettings\r'
expect 'TUI typing settings 0:9:0:q'
send '/typesettings 0:13:0:s\r'
expect 'TUI typing settings 0:13:0:s'
send '/remotetypesettings\r'
expect 'Browser typing settings 1:25:2:q'
send '/type No browser yet\r'
expect 'No active browser available for typing'
browser_start
browser_sees 'any(.[]; .http_status == 101) and any(.[]; .type == "session" and .disable_auto_resend == "1")'
wait_for browser_sees 'any(.[]; .type == "completion_provider" and .trigger == "@" and .strip == "1")'
printf '%s\n' 'action=complete&request=slash&text=%2F&cursor=1&start=0&end=1&resolve=%2F&all=0' >&8
wait_for browser_sees 'any(.[]; .type == "complete_end" and .request == "slash" and .status == "ok")'
browser_sees 'any(.[]; .type == "complete" and .request == "slash" and .candidate == "/status")'
browser_sees 'any(.[]; .type == "complete" and .request == "slash" and .candidate == "/browser_shell")'
browser_sees 'all(.[]; .type != "complete" or .candidate != "/takeover")'
printf '%s\n' 'action=complete&request=files&text=%40browser-files%2F&cursor=15&start=0&end=15&resolve=%40browser-files%2F&all=0' >&8
wait_for browser_sees 'any(.[]; .type == "complete_end" and .request == "files" and .status == "ok")'
browser_sees 'any(.[]; .type == "complete" and .request == "files" and .value == "browser-files/example.txt")'
printf '%s\n' 'action=complete&request=shell-file&text=%21echo%20%40browser-files%2F&cursor=21&start=6&end=21&resolve=%40browser-files%2F&all=0' >&8
wait_for browser_sees 'any(.[]; .type == "complete_end" and .request == "shell-file" and .status == "declined")'
browser_sees 'all(.[]; .type != "complete" or .request != "shell-file")'
printf '%s\n' 'action=complete&request=outside&text=%40outside%2F&cursor=9&start=0&end=9&resolve=%40outside%2F&all=0' >&8
wait_for browser_sees 'any(.[]; .type == "complete_end" and .request == "outside" and .status == "error")'
wait_for browser_sees 'any(.[]; .type == "status" and .text == "Ready (agent: default)")'
printf '%s\n' 'action=send&text=%2Fwebui&request=status&request_seq=1' >&8
wait_for browser_sees 'any(.[]; .type == "delta" and .role == "assistant" and ((.data | @base64d) | startswith("Web UI is running at ")))'
printf '%s\n' 'action=send&text=%2Fmodel+gpt-6.1-sol&request=model&request_seq=2' >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "model")'
wait_for browser_sees 'any(.[]; .type == "delta" and .role == "assistant" and ((.data | @base64d) | contains("Model changed to") and contains("gpt-6.1-sol")))'
wait_for has "$term/feed" 'Model changed to gpt-6.1-sol'
[[ $(requests) == 0 ]]
printf '%s\n' 'action=send&text=%E2%80%83%2Ftakeover%C2%A0&request=unavailable&request_seq=3' >&8
wait_for browser_sees 'any(.[]; .type == "error" and .request == "unavailable" and .text == "Command unavailable in this view.")'
base64 -d >"$root/browser-image.png" <<'EOF'
iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+aAn8AAAAASUVORK5CYII=
EOF
image_bytes=$(wc -c <"$root/browser-image.png")
printf '%s\n' 'action=image_begin&id=oversize&media_type=image%2Fpng&size=129' >&8
wait_for browser_sees 'any(.[]; .type == "image_error" and .id == "oversize" and (.text | contains("limit")))'
printf 'action=image_begin&id=cancelled&media_type=image%%2Fpng&size=%s\n' "$image_bytes" >&8
wait_for browser_sees 'any(.[]; .type == "image_credit" and .id == "cancelled")'
printf '%s\n' 'action=image_cancel&id=cancelled' >&8
printf 'action=image_begin&id=upload&media_type=image%%2Fpng&size=%s&filename=..%%2Fignored.png\n' "$image_bytes" >&8
wait_for browser_sees 'any(.[]; .type == "image_credit" and .id == "upload")'
printf 'binary:%s\n' "$(head -c 5 "$root/browser-image.png" | base64 -w0)" >&8
wait_for browser_sees '[.[] | select(.type == "image_credit" and .id == "upload")] | length == 2'
printf 'binary:%s\n' "$(tail -c +6 "$root/browser-image.png" | base64 -w0)" >&8
wait_for browser_sees '[.[] | select(.type == "image_credit" and .id == "upload")] | length == 3'
printf '%s\n' 'action=image_end&id=upload' >&8
wait_for browser_sees 'any(.[]; .type == "image_done" and .id == "upload")'
stored=$(jq -er 'select(.type == "image_done" and .id == "upload") | .path' "$root/browser.jsonl")
[[ "$stored" == "$root/cache/cai/clipboard/"*.png && $(stat -c %a "$stored") == 600 ]]
cmp "$stored" "$root/browser-image.png"
[[ $(find "$root/cache/cai/clipboard" -type f | wc -l) == 1 ]]
send='action=send&text=Browser+prompt&request=first&request_seq=4'
printf '%s\n' "$send" >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "first")'
wait_for has "$term/feed" 'BROWSER_IN_FLIGHT'
printf '%s\n' 'action=send&text=Original+queue+text&request=queued&request_seq=5' >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "queued") and any(.[]; .type == "queue_text" and (.data | @base64d) == "Original queue text")'
read -r item revision < <(jq -r 'select(.type == "queue_item") | "\(.id) \(.revision)"' "$root/browser.jsonl" | tail -1)
printf 'action=edit&text=+Revised+queue+text+&request=edit&id=%s&revision=%s&request_seq=6\n' "$item" "$revision" >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "edit") and
  any(.[]; .type == "queue_text" and (.data | @base64d) == " Revised queue text ")'
printf 'action=edit&text=Stale+queue+edit&request=stale&id=%s&revision=%s&request_seq=7\n' "$item" "$revision" >&8
wait_for browser_sees 'any(.[]; .type == "error" and .request == "stale")'
release
wait_for browser_sees 'any(.[]; .type == "delta" and .role == "assistant" and (.data | @base64d) == "BROWSER_ANSWER")'
wait_for has "$term/feed" 'BROWSER_ANSWER'
wait_for has "$term/feed" 'EDITED_QUEUE_ANSWER'
jq -se '.[0].model == "gpt-6.1-sol"' "$root/peer/requests.jsonl" >/dev/null
contains "$root/peer/requests.jsonl" 'Revised queue text'
absent "$root/peer/requests.jsonl" 'Original queue text'
printf '%s\n' "$send" >&8
printf '%s\n' 'action=send&text=%2Fhelp&request=help&request_seq=8' >&8
wait_for browser_feed_has 'Workspace connections'
if browser_feed_has '/takeover'; then fail 'Browser help exposed a terminal ownership command'; fi
printf '%s\n' 'action=steer&text=%E2%80%83%C2%A0&request=blank&request_seq=9' >&8
wait_for browser_sees 'any(.[]; .type == "error" and .request == "blank")'
browser_close
browser_start
wait_for browser_sees 'any(.[]; .type == "delta" and .role == "assistant" and (.data | @base64d) == "BROWSER_ANSWER")'
[[ $(requests) == 2 ]]

plan '{"plan":["BROWSER DEMO ANSWER","BROWSER TYPE ANSWER"]}'
exec 9<>"/dev/tcp/${prompt%:*}/${prompt##*:}"
printf 'Browser demo ' >&9
browser_sees 'all(.[]; .type != "simulate_begin")'
printf '\342\202\254' >&9
exec 9>&-
wait_for browser_sees 'any(.[]; .type == "simulate_end")'
browser_sees 'any(.[]; .type == "simulate_begin" and .start == "1000" and .pace == "25" and .submit == "2000" and .mode == "q" and .id == null)'
browser_sees 'any(.[]; .type == "simulate_text" and .text == "Browser demo €")'
# A second TCP handoff needs no browser acknowledgement about the first.
printf 'Browser second handoff' | "$cli" --feed-tcp "$prompt" >"$root/feeder.log"
wait_for browser_sees '[.[] | select(.type == "simulate_end")] | length == 2'
[[ $(requests) == 2 ]]
printf '%s\n' 'action=send&text=Browser+demo+%E2%82%AC&request=demo&request_seq=2' >&8
wait_for has "$term/feed" 'BROWSER DEMO ANSWER'

# The TUI keeps its controls while the browser uses the shared typing profile.
wait_for tui_controls_workspace
send '/remotetypesettings 2:50:1:s\r'
expect 'Browser typing settings 2:50:1:s'
send '/remotetypesettings -1:0:0:q\r'
expect 'Usage: /remotetypesettings'
send '/typesettings\r'
expect 'TUI typing settings 0:13:0:s'
printf '%s\n' 'action=send&text=%2Ftype+Browser+slash+prompt&request=type&request_seq=4' >&8
wait_for browser_sees '[.[] | select(.type == "simulate_end")] | length == 3'
browser_sees 'any(.[]; .type == "simulate_begin" and .start == "2000" and .pace == "50" and .submit == "1000" and .mode == "s")'
browser_sees 'any(.[]; .type == "simulate_text" and .text == "Browser slash prompt")'
[[ $(requests) == 3 ]]
printf '%s\n' 'action=steer&text=Browser+slash+prompt&request=typed&request_seq=5' >&8
wait_for has "$term/feed" 'BROWSER TYPE ANSWER'
[[ $(requests) == 4 ]]

# The web listener can stop while a provider response is held open.
wait_for tui_controls_workspace
send '!printf "COMMANDS_VIEW_%s\\n" LIVE\r'
expect 'Shell command exited 0'
wait_for browser_sees 'any(.[]; .type == "transcript_open" and .title == "Commands")'
commands_seen() {
  jq -j 'select(.type == "transcript_data").data | @base64d' "$root/browser.jsonl" |
    grep -Fq 'COMMANDS_VIEW_LIVE'
}
wait_for commands_seen
send '\024'
expect '/ search'
send '\024'
plan '{"plan":[{"pause":true,"pause_complete":true,"pause_text":"WEBUI_TURN_IN_FLIGHT\n\n","text":"TURN_FINISHED"}]}'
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
[[ $(requests) == 5 ]]

send '/webui now\r'
expect 'Usage: /webui [on|off|PORT]'
send '/webui on\r'
expect 'Web UI is running at'
url=$(sed -nE 's/.*Web UI is running at (http:\/\/127\.0\.0\.1:[0-9]+\/).*/\1/p' "$term/feed" | tail -1)
curl -fsS "$url" >/dev/null
send '/webui on\r'
expect "Web UI is running at $url"
browser_start
wait_for commands_seen
terminal_close
# The browser remains usable after the last TUI leaves a persistent owner.
curl -fsS "$url" >/dev/null
wait_for browser_sees '[.[] | select(.type == "status")][-1].text == "Ready (agent: default)"'
printf '%s\n' 'action=send&text=%2Ftype+Browser+alone&request=type-alone&request_seq=1' >&8
wait_for browser_sees 'any(.[]; .type == "simulate_text" and .text == "Browser alone")'
plan '{"plan":["PERSISTENT BROWSER ANSWER"]}'
printf '%s\n' 'action=send&text=Continue+without+a+terminal&request=alone&request_seq=2' >&8
wait_for browser_sees 'any(.[]; .type == "delta" and .role == "assistant" and (.data | @base64d) == "PERSISTENT BROWSER ANSWER")'
[[ $(requests) == 6 ]]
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
run -xw "$(cat "$root/peer/port")"
bad
jq -se 'any(.[]; .operation == "controller event" and (.msg | test("Address (already )?in use")))' "$root/stderr" >/dev/null

# Plain interactive cai launches the same service from its quiet owner.
terminal_start --browser-shell --disable-tui-shell
send '/browser_shell\r'; expect 'Browser shell access is on.'
send '/webui\r'
expect 'Web UI is off.'
send '/webui on\r'
expect 'Web UI is running at'
url=$(sed -nE 's/.*Web UI is running at (http:\/\/127\.0\.0\.1:[0-9]+\/).*/\1/p' "$term/feed" | tail -1)
curl -fsS "$url" >/dev/null
browser_start
wait_for browser_sees '[.[] | select(.type == "capabilities")][-1].terminal == "/terminal"'
send '/browser_shell off\r'; expect 'Browser shell access is off.'
wait_for browser_sees '[.[] | select(.type == "capabilities")][-1] | .edit == "1" and .terminal == null'
"$python" "$support/fixtures/websocket_peer.py" "${url}terminal/events" </dev/null >"$root/shell-disabled"
json "$root/shell-disabled" '.http_status == 404'
send '/browser_shell toggle\r'; expect 'Usage: /browser_shell [on|off]'
send '/browser_shell\r'; expect 'Browser shell access is off.'
mkfifo "$root/second-browser-input"
exec 5<>"$root/second-browser-input"
"$python" "$support/fixtures/websocket_peer.py" "$url" <&5 >"$root/second-browser.jsonl" &
second_browser_pid=$!
second_browser_sees() { jq -se "$1" "$root/second-browser.jsonl" >/dev/null 2>&1; }
wait_for second_browser_sees '[.[] | select(.type == "capabilities")][-1] | .edit == "1" and .terminal == null'
printf '%s\n' 'action=send&text=%2Fbrowser_shell+on&request=enable-shell&request_seq=1' >&8
wait_for browser_sees '[.[] | select(.type == "capabilities")][-1].terminal == "/terminal"'
wait_for second_browser_sees '[.[] | select(.type == "capabilities")][-1].terminal == "/terminal"'
wait_for browser_feed_has 'Browser shell access is on.'
send '/browser_shell on\r'; expect 'Browser shell access is on.'
mkfifo "$root/shell-input"
exec 6<>"$root/shell-input"
browser_shell_start() {
  "$python" "$support/fixtures/websocket_peer.py" "${url}terminal/events" <&6 >"$root/shell.jsonl" &
  shell_pid=$!
  printf '%s\n' 'action=open&rows=18&columns=60' >&6
  wait_for has "$root/shell.jsonl" '"input_credit"'
}
browser_shell_start
printf '%s\n' 'action=resize&rows=29&columns=85' >&6
printf 'binary:%s\n' "$(printf 'stty -echo; pwd; stty size; exit 17\n' | base64 -w0)" >&6
shell_exited() { jq -se 'any(.[]; .type == "exit" and .status == "17")' "$root/shell.jsonl" >/dev/null 2>&1; }
wait_for shell_exited
jq -j 'select(.binary).binary | @base64d' "$root/shell.jsonl" >"$root/shell-output"
contains "$root/shell-output" "$work"
contains "$root/shell-output" '29 85'
printf '\n' >&6
wait "$shell_pid"
shell_pid=
browser_shell_start
printf 'binary:%s\n' "$(printf 'echo $$ > browser-shell.pid; exec /bin/sleep 60\n' | base64 -w0)" >&6
wait_for test -s "$work/browser-shell.pid"
browser_child=$(cat "$work/browser-shell.pid")
printf '%s\n' 'action=send&text=%2Fbrowser_shell+off&request=disable-shell&request_seq=2' >&8
wait_for browser_sees '[.[] | select(.type == "capabilities")][-1] | .edit == "1" and .terminal == null'
wait_for second_browser_sees '[.[] | select(.type == "capabilities")][-1] | .edit == "1" and .terminal == null'
wait "$shell_pid"
shell_pid=
browser_shell_stopped() { ! kill -0 "$browser_child" 2>/dev/null; }
wait_for browser_shell_stopped
exec 6>&-
printf '\n' >&5
wait "$second_browser_pid"
second_browser_pid=
exec 5>&-
send '\033s'
expect 'TUI shells are disabled'
printf '%s\n' 'action=send&text=%2Ftype+Without+TCP&request=direct&request_seq=3' >&8
wait_for browser_sees 'any(.[]; .type == "simulate_text" and .text == "Without TCP")'
printf '%s\n' 'action=send&text=%2Fwebui+off&request=stop&request_seq=4' >&8
expect 'Web UI is off.'
wait "$browser_pid"
browser_pid=
exec 8>&-
web_closed "$url"
send '/webui\r'
expect 'Web UI is off.'
send '/browser_shell on\r'; expect 'Browser shell access is on.'
send '/webui on\r'
expect 'Web UI is running at'
url=$(sed -nE 's/.*Web UI is running at (http:\/\/127\.0\.0\.1:[0-9]+\/).*/\1/p' "$term/feed" | tail -1)
browser_start
wait_for browser_sees 'any(.[]; .type == "status" and .text == "Ready (agent: default)")'
wait_for browser_sees '[.[] | select(.type == "capabilities")][-1].terminal == "/terminal"'
review=$(jq -c . "$support/fixtures/review.json")
plan "$(jq -nc --arg review "$review" '{plan:[$review]}')"
send '/review custom Inspect browser feed parity\r'
expect 'Review finished'
wait_for browser_feed_has 'Review started'
wait_for browser_feed_has 'One issue found'
wait_for browser_feed_has 'Review finished'
before=$(requests)
printf 'Shared input fixture\n' >"$work/shared-input.txt"
plan '{"plan":[{"reasoning":["**Checking the shared input**"],"pause":true,"pause_text":"SHARED TURN IN FLIGHT\n\n","tool":"read_file","arguments":{"path":"shared-input.txt"}},"SHARED STEER ANSWER","SHARED BROWSER ANSWER","SHARED TERMINAL ANSWER"]}'
send 'start the shared turn\r'; expect 'SHARED TURN IN FLIGHT'
wait_for browser_sees 'any(.[]; .type == "status" and .busy == "1" and .text == "Checking the shared input (agent: default)")'
browser_sees 'all(.[]; .type != "status" or (.text | contains("Observing workspace.") | not))'
browser_sees 'all(.[]; .type != "delta" or (.data | @base64d | contains("Checking the shared input") | not))'
send 'Private terminal draft'; expect_prompt 'Private terminal draft'
printf '%s\n' 'action=send&text=Queued+browser+prompt&request=shared-q&request_seq=1' >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "shared-q")'
expect 'Queued browser prompt'
printf '%s\n' 'action=steer&text=%E2%80%83Browser+steer+at+boundary%C2%A0&request=shared-s&request_seq=2' >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "shared-s") and
  any(.[]; .type == "queue_item" and .mode == "steer") and
  any(.[]; .type == "queue_text" and (.data | @base64d) == "Browser steer at boundary")'
expect_prompt 'Private terminal draft'
browser_sees 'all(.[]; .type != "queue_text" or (.data | @base64d) != "Private terminal draft")'
send '\r'
wait_for browser_sees 'any(.[]; .type == "queue_text" and (.data | @base64d) == "Private terminal draft")'
item=$(jq -sr '[.[] | select(.type == "queue_text" and (.data | @base64d) == "Private terminal draft") | .id][-1]' "$root/browser.jsonl")
revision=$(jq -sr --arg id "$item" '[.[] | select(.type == "queue_item" and .id == $id) | .revision][-1]' "$root/browser.jsonl")
printf 'action=edit&text=Edited+terminal+prompt&request=shared-edit&id=%s&revision=%s&request_seq=3\n' "$item" "$revision" >&8
wait_for browser_sees 'any(.[]; .type == "accepted" and .request == "shared-edit")'
release
wait_for has "$term/feed" 'SHARED TERMINAL ANSWER'
wait_for browser_sees 'any(.[]; .type == "delta" and .role == "assistant" and (.data | @base64d) == "SHARED TERMINAL ANSWER")'
wait_for browser_feed_has 'Read shared-input.txt'
browser_sees 'any(.[]; .type == "begin" and .label == "Read shared-input.txt" and
  .tone == "success" and (.timestamp | test("^[0-9]{6}")))'
tail -n +"$((before + 1))" "$root/peer/requests.jsonl" >"$root/shared-requests.jsonl"
jq -es 'length == 4 and
  (.[1].input | tostring | contains("Browser steer at boundary")) and
  (.[2].input | tostring | contains("Queued browser prompt")) and
  (.[3].input | tostring | contains("Edited terminal prompt")) and
  all(.[]; .input | tostring | contains("Private terminal draft") | not)' "$root/shared-requests.jsonl" >/dev/null
plan '{"plan":[{"pause":true,"pause_text":"BROWSER CAN CANCEL\n\n","text":"MUST NOT FINISH"}]}'
send 'Cancel this turn from the browser\r'; expect 'BROWSER CAN CANCEL'
printf '%s\n' 'action=cancel' >&8
expect 'WARN: Turn stopped.'
wait_for browser_sees '[.[] | select(.type == "begin" and .tone == "warning" and .label == "WARN: Turn stopped.")] | length == 1'
wait_for browser_sees '[.[] | select(.type == "status")][-1].text == "Ready (agent: default)"'
run --build "$root/browser_agent" --use default; ok
run --make "$root/browser_agent"; ok
send '/use browser_agent\r'; expect 'browser_agent is active'
wait_for browser_sees '[.[] | select(.type == "status")][-1].text == "Ready (agent: browser_agent)"'
plan '{"plan":[{"pause":true,"pause_text":"LAST TUI TURN IN FLIGHT\n\n","text":"LAST TUI FINAL"}]}'
send 'Finish this turn after I leave\r'
wait_for has "$term/feed" 'LAST TUI TURN IN FLIGHT'
terminal_close
kill -0 "$browser_pid"
curl -fsS "$url" >/dev/null
release
wait_for web_closed "$url"
wait "$browser_pid"
browser_pid=
exec 8>&-
[[ $(requests) == $((before + 6)) ]]
run --list-all; ok
id=$(awk 'NR==1 {print $1}' "$root/stdout")
run --export "$id" --export-out "$root/last-tui.md"; ok
contains "$root/last-tui.md" 'LAST TUI FINAL'
