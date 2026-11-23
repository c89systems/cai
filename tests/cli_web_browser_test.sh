#!/usr/bin/env bash
# Exercise the actual served Softline UI through the local WebDriver HTTP API.
cli_fixture_parent=$(realpath "$(dirname "$0")/../build")
source "$(dirname "$0")/cli_test_common.sh"
browser=$1 driver=$2
if [[ ! -x $browser || ! -x $driver ]]; then
  cleanup 77
fi
server_pid= driver_pid= session=
finish_browser() {
  local result=$?
  if [[ -n $session ]]; then
    curl -fsS --max-time 2 -X DELETE "$driver_url/session/$session" >/dev/null 2>&1 || :
  fi
  if [[ -n $driver_pid ]]; then kill "$driver_pid" 2>/dev/null || :; wait "$driver_pid" 2>/dev/null || :; fi
  if [[ -n $server_pid ]]; then kill "$server_pid" 2>/dev/null || :; wait "$server_pid" 2>/dev/null || :; fi
  if ((result)); then tail -n 20 "$root/driver.log" "$root/server.log" >&2 || :; fi
  cleanup "$result"
}
trap finish_browser EXIT

peer_start
plan '{"plan":["**Browser Markdown rendered.**","**Second session ready.**"]}'
"${base[@]}" -x -N --runtime-dir "$root/run" --web --prompt-listener 0 \
  --remote-type-settings 0:0:0:q >"$root/server.out" 2>"$root/server.log" &
server_pid=$!
"$driver" --port=0 --verbose --enable-chrome-logs >"$root/driver.log" 2>&1 &
driver_pid=$!
wait_for has "$root/server.log" '"event":"web_ready"'
driver_port() {
  sed -nE 's/.*(started successfully|successfully started) on port ([0-9]+).*/\2/p' "$root/driver.log"
}
driver_ready() { port=$(driver_port); [[ -n $port ]]; }
wait_for driver_ready
url=$(jq -er 'select(.event == "web_ready") | .url' "$root/server.log")
listener=$(jq -er 'select(.event == "web_ready") | .prompt_listener' "$root/server.log")
driver_url="http://127.0.0.1:$port"
post() {
  curl --fail-with-body -sS --max-time 4 -H 'Content-Type: application/json' --data "$2" "$driver_url/$1"
}
session=$(post session "$(jq -nc --arg binary "$browser" '{
  capabilities:{alwaysMatch:{browserName:"chrome","goog:chromeOptions":{binary:$binary,
    args:["--headless","--no-sandbox","--disable-gpu","--disable-dev-shm-usage","--disable-background-networking"]}}}
}')" | jq -er .value.sessionId)
post "session/$session/url" "$(jq -nc --arg url "$url" '{url:$url}')" >/dev/null
evaluate() {
  post "session/$session/execute/sync" "$(jq -nc --arg script "$1" '{script:$script,args:[]}')"
}
satisfied() { evaluate "$1" | jq -e '.value == true' >/dev/null; }
send_browser() {
  local text
  text=$(jq -nc --arg input "$1" '$input')
  evaluate "const p = document.getElementById('prompt'); p.value = $text;
    p.dispatchEvent(new Event('input', {bubbles:true}));
    document.getElementById('composer').requestSubmit();" >/dev/null
}
wait_for satisfied 'return document.getElementById("connection").textContent === "Connected" && !document.getElementById("prompt").disabled'
send_browser '/remotetypesettings'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Browser typing settings 0:0:0:q")'
printf 'Typed from TCP\nsecond line €' | "$cli" --feed-tcp "$listener" >"$root/feeder.log" 2>&1
wait_for satisfied 'return [...document.querySelectorAll("#messages strong")].some(e => e.textContent === "Browser Markdown rendered.")'
jq -es 'length == 1 and (.[0].input | tostring | contains("Typed from TCP\\nsecond line €"))' "$root/peer/requests.jsonl" >/dev/null
send_browser "!printf '<b>literal shell bytes</b>\\n'"
wait_for satisfied 'return [...document.querySelectorAll("#messages pre")].some(e => e.textContent.includes("<b>literal shell bytes</b>"))'
send_browser '/nonesuch'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Unknown command")'
post "session/$session/refresh" '{}' >/dev/null
wait_for satisfied 'return [...document.querySelectorAll("#messages pre")].some(e => e.textContent.includes("<b>literal shell bytes</b>"))'
wait_for satisfied 'return document.getElementById("connection").textContent === "Connected" && !document.getElementById("prompt").disabled'

# Paste goes through the served JS handlers and the binary credit protocol.
evaluate 'const p = document.getElementById("prompt");
  const png = Uint8Array.from(atob("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+aAn8AAAAASUVORK5CYII="), c => c.charCodeAt(0));
  const data = new DataTransfer();
  data.items.add(new File([png], "paste.png", {type:"image/png"}));
  p.dispatchEvent(new ClipboardEvent("paste", {clipboardData:data, bubbles:true, cancelable:true}));' >/dev/null
wait_for satisfied 'return /\/clipboard\/[^ ]+\.png/.test(document.getElementById("prompt").value)'
image=$(evaluate 'return document.getElementById("prompt").value' | jq -er .value)
[[ $image == "$root/cache/cai/clipboard/"*.png && -s $image ]]

# A session switch reconnects the served client and takes a new replay window.
send_browser '/new'
wait_for satisfied 'return document.getElementById("connection").textContent === "Connected" &&
  !document.getElementById("prompt").disabled &&
  !document.getElementById("messages").textContent.includes("Browser Markdown rendered.")'
send_browser 'After browser reconnect'
wait_for satisfied 'return [...document.querySelectorAll("#messages strong")].some(e => e.textContent === "Second session ready.")'
[[ $(requests) == 2 ]]
