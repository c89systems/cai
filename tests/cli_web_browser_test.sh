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
    if ((result)); then
      evaluate 'return {draft: document.getElementById("prompt").value,
        ghost: document.getElementById("completion-ghost").textContent};' >&2 || :
      evaluate 'return [...document.querySelectorAll("#messages article")].map(e => ({
        label:e.querySelector(".feed-label")?.textContent,
        output:e.querySelector(".feed-text")?.textContent,
        text:e.querySelector(".body")?.textContent.slice(0,80)
      }));' >&2 || :
      evaluate 'return [...document.querySelectorAll("#transcripts .xterm-rows > div")].map(row => row.textContent);' >&2 || :
    fi
    curl -fsS --max-time 2 -X DELETE "$driver_url/session/$session" >/dev/null 2>&1 || :
  fi
  if [[ -n $driver_pid ]]; then kill "$driver_pid" 2>/dev/null || :; wait "$driver_pid" 2>/dev/null || :; fi
  if [[ -n $server_pid ]]; then kill "$server_pid" 2>/dev/null || :; wait "$server_pid" 2>/dev/null || :; fi
  if ((result)); then tail -n 20 "$root/driver.log" "$root/server.log" >&2 || :; fi
  cleanup "$result"
}
trap finish_browser EXIT

peer_start
cat >"$root/forms.ini" <<INI
[mcp.forms]
endpoint = "${endpoint%/v1}/mcp/forms"
protocol_version = "2026-07-28"
eager = true
approval_timeout_ms = 5000
INI
base+=(--mcp --config "$root/forms.ini")
printf '%s\n' '{"models":[{"provider":"custom","id":"gpt-5.6-luna","reasoning_efforts":["medium","high"]},{"provider":"custom","id":"gpt-6-astra"}]}' >"$root/models.json"
base+=(--model-metadata "$root/models.json")
printf 'context\nold value\n' >"$work/browser-diff.txt"
printf -v padding '%2030s' ''
patch=$(printf '*** Begin Patch\n*** Update File: browser-diff.txt\n@@\n context\n-old value\n+new %s tail\n*** End Patch' "${padding// /x}")
command="printf 'command %s\\n' 'started'; while [ ! -f command-release ]; do sleep .02; done; printf 'command %s\\n' 'finished'"
interrupt="printf '%s\\n' 'before interrupt'; kill -s INT \$\$"
interrupt_label='e => e?.textContent.startsWith("Interrupted ") && e.textContent.endsWith(" (SIGINT)")'
interrupt_result='[signal 2]'
if [[ $(uname -s) == Linux ]]; then
  # Bubblewrap returns 128 + signal for commands killed inside the sandbox.
  interrupt_label='e => e?.textContent.startsWith("Failed ") && e.textContent.endsWith(" (exit 130)")'
  interrupt_result='[exit 130]'
fi
plan "$(jq -nc --arg patch "$patch" --arg command "$command" --arg interrupt "$interrupt" '{
  plan:[{tool:"exec_command",arguments:{cmd:$command,yield_time_ms:0}},
        {tool:"exec_command",arguments:{cmd:$interrupt,yield_time_ms:0}},
        {tool:"apply_patch",arguments:$patch},
        "**Browser Markdown rendered.**","**Second session ready.**"]}')"
web_ready() {
  url=$(jq -er 'select(.event == "web_ready") | .url' "$root/server.log" 2>/dev/null)
}
start_server() {
  : >"$root/server.log"
  "${base[@]}" -x "$@" --terminal --foreground --runtime-dir "$root/run" --web --prompt-listener 0 \
    --remote-type-settings 0:0:0:q >"$root/server.out" 2>>"$root/server.log" &
  server_pid=$!
  wait_for web_ready
}
start_server -N
"$driver" --port=0 --verbose --enable-chrome-logs >"$root/driver.log" 2>&1 &
driver_pid=$!
driver_port() {
  sed -nE 's/.*(started successfully|successfully started) on port ([0-9]+).*/\2/p' "$root/driver.log"
}
driver_ready() { port=$(driver_port); [[ -n $port ]]; }
wait_for driver_ready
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
wait_for satisfied 'return document.getElementById("connection").textContent === "Connected" &&
  !document.getElementById("prompt").disabled && document.getElementById("chat").classList.contains("welcome-state")'
send_browser $'\u2003\u00a0'
wait_for satisfied 'return document.getElementById("send").disabled &&
  document.getElementById("prompt").value === "\u2003\u00a0" && !document.querySelector("#messages article")'
send_browser $'\u2003 /remotetypesettings \u00a0'
wait_for satisfied 'return [...document.querySelectorAll("#messages article")].some(e =>
  e.textContent.includes("Browser typing settings 0:0:0:q") &&
  !e.querySelector(".feed-timestamp, .copy"));'
wait_for satisfied 'return [...document.querySelectorAll("#messages article.user .body")].some(e =>
  e.textContent === "/remotetypesettings") && !document.getElementById("chat").classList.contains("welcome-state");'
printf 'Typed from TCP\nsecond line €' | "$cli" --feed-tcp "$listener" >"$root/feeder.log" 2>&1
wait_for satisfied 'const feed = document.getElementById("messages");
  const labels = [...feed.querySelectorAll(".feed-label")];
  const running = labels.find(e => e.textContent.startsWith("Running "));
  return !labels.some(e => e.textContent.startsWith("Ran ")) &&
    running?.closest(".feed-card").querySelector(".feed-text")?.textContent === "command started\n";'
evaluate 'document.getElementById("transcript-toggle").click();' >/dev/null
wait_for satisfied 'return document.getElementById("transcript-screen").textContent.includes("command started");'
touch "$work/command-release"
wait_for satisfied 'return [...document.querySelectorAll("#messages strong")].some(e => e.textContent === "Browser Markdown rendered.")'
wait_for satisfied 'const commands = document.getElementById("transcript-screen").textContent;
  return commands.includes("command-release") && commands.includes("command finished");'
evaluate 'document.getElementById("transcript-close").click();' >/dev/null
jq -es 'length == 4 and (.[0].input | tostring | contains("Typed from TCP\\nsecond line €"))' "$root/peer/requests.jsonl" >/dev/null
feed_rendered='const feed = document.getElementById("messages");
  const diff = feed.querySelector(".feed-diff");
  const card = diff?.closest(".feed-card");
  const added = diff?.querySelectorAll(".diff-row.added");
  const completion = [...feed.querySelectorAll(".feed-label")].filter(e => e.textContent.startsWith("Ran "));
  const running = [...feed.querySelectorAll(".feed-label")].find(e => e.textContent.startsWith("Running "));
  const outputLabel = running || completion[0];
  const commandOutput = outputLabel?.closest(".feed-card").querySelector(".feed-text");
  const interrupted = [...feed.querySelectorAll(".feed-label")].find('"$interrupt_label"');
  const response = [...feed.querySelectorAll("article.assistant")].find(e =>
    e.querySelector("strong")?.textContent === "Browser Markdown rendered.");
  return completion.length === 1 && commandOutput?.textContent === "command started\ncommand finished\n" &&
    (!running || !!(running.compareDocumentPosition(completion[0]) & Node.DOCUMENT_POSITION_FOLLOWING)) &&
    interrupted?.textContent.includes("kill -s INT") === true &&
    interrupted.closest(".feed-card").dataset.tone === "error" &&
    /^\d{6}/.test(interrupted.closest("article").querySelector(".feed-timestamp")?.textContent || "") &&
    !feed.textContent.includes("exit=-1") && !feed.textContent.includes("signal=2") &&
    !feed.textContent.includes("Output from ") &&
    card?.querySelector(".feed-label")?.textContent.endsWith("browser-diff.txt") === true &&
    !!(completion[0].compareDocumentPosition(card) & Node.DOCUMENT_POSITION_FOLLOWING) &&
    card.dataset.tone === "success" &&
    /^\d{6}/.test(diff.closest("article").querySelector(".feed-timestamp")?.textContent || "") &&
    diff.querySelector(".diff-row.header")?.textContent.startsWith("@@") &&
    diff.querySelector(".diff-row.context")?.textContent.trim() === "1  context" &&
    diff.querySelector(".diff-row.removed")?.textContent.trim() === "2 -old value" &&
    added.length === 1 && added[0].textContent.trim() === "2 +new " + "x".repeat(2030) + " tail" &&
    !!response?.querySelector(".copy") && !!response.querySelector(".feed-timestamp") &&
    !feed.querySelector(".note .copy, .user .copy, .user .feed-timestamp") &&
    !!(card.compareDocumentPosition(response) & Node.DOCUMENT_POSITION_FOLLOWING);'
wait_for satisfied "$feed_rendered"
send_browser "!printf '<b>literal shell bytes</b>\\n'"
literal_rendered='return [...document.querySelectorAll("#messages pre.feed-text")].some(e =>
  e.textContent === "<b>literal shell bytes</b>\n" && !e.querySelector("b") &&
  !e.closest("article").querySelector(".copy, .feed-timestamp"));'
wait_for satisfied "$literal_rendered"
send_browser '/nonesuch'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Unknown command")'
send_browser '/help'
command_contrast='const entries = [...document.querySelectorAll("#messages article")];
  const help = entries.find(e => e.querySelector("h1")?.textContent === "Help");
  const settings = entries.find(e => e.textContent.trim() === "Browser typing settings 0:0:0:q");
  const reply = entries.find(e => e.querySelector("strong")?.textContent === "Browser Markdown rendered.");
  const warning = entries.find(e => e.textContent.includes("Unknown command"));
  const cell = help?.querySelector("td");
  if (!cell || !settings || !reply || !warning) return false;
  const foreground = getComputedStyle(reply.querySelector(".body")).color;
  return !document.getElementById("chat").classList.contains("welcome-state") &&
    getComputedStyle(cell).color === foreground &&
    getComputedStyle(settings.querySelector(".body")).color === foreground &&
    getComputedStyle(warning.querySelector(".body")).color !== foreground &&
    !!reply.querySelector(".copy") && !help.querySelector(".copy") && !settings.querySelector(".copy");'
wait_for satisfied "$command_contrast"
post "session/$session/refresh" '{}' >/dev/null
wait_for satisfied "$command_contrast"
wait_for satisfied "$literal_rendered"
wait_for satisfied "$feed_rendered"
wait_for satisfied 'return ![...document.querySelectorAll("#messages .feed-label")].some(e =>
  e.textContent.startsWith("Running "));'
wait_for satisfied 'const matches = '"$interrupt_label"';
return [...document.querySelectorAll("#messages .feed-card")].some(e =>
  matches(e.querySelector(".feed-label")) &&
  e.querySelector(".feed-text")?.textContent === "before interrupt\n");'
wait_for satisfied 'return document.getElementById("connection").textContent === "Connected" && !document.getElementById("prompt").disabled'

# Poll the same managed command across a title-only reasoning section.
send_browser '/background'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Background commands:")'
split="printf 'split %s\\n' first; while [ ! -f release-split ]; do sleep .02; done; printf 'split %s\\n' last; while [ ! -f release-visible ]; do sleep .02; done; printf 'split %s\\n' continued; kill -s INT \$\$"
plan "$(jq -nc --arg split "$split" '{
  plan:[{tool:"exec_command",arguments:{cmd:$split,tty:true,yield_time_ms:100}},
        {reasoning:["**Checking the continued command**"],
         tool:"write_stdin",arguments:{session_id:"terminal-3",chars:"",yield_time_ms:800}},
        {reasoning:["**Checking the final result**\n\nVisible reasoning belongs here."],
         tool:"write_stdin",arguments:{session_id:"terminal-3",chars:"",yield_time_ms:4000}},
        "Split command done.","**Second session ready.**"]}')"
send_browser 'Run the command across two results'
wait_for satisfied 'return document.getElementById("activity").textContent === "Checking the continued command (agent: default)" &&
  [...document.querySelectorAll("#messages .feed-text")].some(e => e.textContent === "split first\n");'
touch "$work/release-split"
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Visible reasoning belongs here")'
touch "$work/release-visible"
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Split command done.")'
split_rendered='const feed = document.getElementById("messages");
  const entries = [...feed.querySelectorAll(".feed-text")].filter(e =>
    e.textContent.includes("split first\n") || e.textContent.includes("split last\n") ||
    e.textContent.includes("split continued\n"));
  const reasoning = [...feed.querySelectorAll("blockquote")].find(e =>
    e.textContent.includes("Visible reasoning belongs here"));
  const outcome = [...feed.querySelectorAll(".feed-label")].filter('"$interrupt_label"')
    .find(e => e.textContent.includes("release-visible"));
  return entries.length === 2 && entries[0].textContent === "split first\nsplit last\n" &&
    entries[1].textContent === "split continued\n" && !!reasoning && !!outcome &&
    !!(entries[1].compareDocumentPosition(outcome) & Node.DOCUMENT_POSITION_FOLLOWING) &&
    /^\d{6}/.test(outcome.closest("article").querySelector(".feed-timestamp")?.textContent || "") &&
    !!(entries[0].compareDocumentPosition(reasoning) & Node.DOCUMENT_POSITION_FOLLOWING) &&
    !!(reasoning.compareDocumentPosition(entries[1]) & Node.DOCUMENT_POSITION_FOLLOWING) &&
    entries[0].closest(".feed-card")?.querySelector(".feed-label")?.textContent.includes("release-split") &&
    !feed.textContent.includes("Checking the continued command") &&
    !feed.textContent.includes("Checking the final result");'
wait_for satisfied "$split_rendered"
post "session/$session/refresh" '{}' >/dev/null
wait_for satisfied "$split_rendered"
wait_for satisfied 'return document.getElementById("connection").textContent === "Connected" &&
  document.getElementById("activity").textContent === "Ready (agent: default)" && !document.getElementById("prompt").disabled'

# A fresh headless process must fill Commands from the same saved session.
kill -TERM "$server_pid"
wait "$server_pid"
server_pid=
start_server
wait_for has "$root/server.log" '"event":"workspace_ready"'
restored_session=$(jq -er 'select(.event == "workspace_ready") | .session_id' "$root/server.log")
post "session/$session/url" "$(jq -nc --arg url "$url" '{url:$url}')" >/dev/null
wait_for satisfied "$split_rendered"
evaluate 'document.getElementById("transcript-toggle").click();' >/dev/null
commands_rendered='const rows = Array.from(document.querySelectorAll("#transcripts .xterm-rows > div"), row => row.textContent.trim()).filter(Boolean);
  const pipe = rows.indexOf("command started"), pty = rows.indexOf("split first");
  return pipe > 0 && rows.some(row => row.startsWith("$ printf") && row.includes("command-release")) &&
    rows[pipe+1] === "command finished" &&
    pty > pipe && rows.some(row => row.startsWith("$ printf") && row.includes("release-split")) && rows[pty+1] === "split last" &&
    rows[pty+2] === "split continued" && rows[pty+3] === "'"$interrupt_result"'" &&
    rows.filter(row => row === "split first").length === 1;'
wait_for satisfied "$commands_rendered"
evaluate 'document.getElementById("transcript-close").click();' >/dev/null

# The TUI receives the same workspace Commands buffer on a new attachment.
terminal_start --runtime-dir "$root/run" --terminal --foreground
send '\024'
expect '/ search'
expect 'split continued'
send '/split continued\r'
expect 'nN match'
send n
expect 'No further match'
send q
send_browser '/model gpt-6.1-sol'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Model changed to gpt-6.1-sol");'
expect 'Model changed to gpt-6.1-sol'
terminal_close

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
  !document.getElementById("prompt").readOnly &&
  !document.getElementById("messages").textContent.includes("Browser Markdown rendered.")'
send_browser 'After browser reconnect'
wait_for satisfied 'return [...document.querySelectorAll("#messages strong")].some(e => e.textContent === "Second session ready.")'
send_browser "/resume $restored_session"
wait_for satisfied 'return document.getElementById("connection").textContent === "Connected" &&
  !document.getElementById("prompt").readOnly &&
  !document.getElementById("messages").textContent.includes("Second session ready.")'
wait_for satisfied "$split_rendered"
evaluate 'document.getElementById("transcript-toggle").click();' >/dev/null
wait_for satisfied "$commands_rendered"
[[ $(requests) == 9 ]]
evaluate 'document.getElementById("transcript-close").click();' >/dev/null

# Read-only commands may run inside one response at a complete output boundary.
# Deliberately offer them between two parts of a word in both document roles.
plan '{"plan":[{"reasoning":["**Working through the answer**\n\nConsider the three"],
  "reasoning_gate":"reasoning-end","reasoning_tail":["-hour session."],
  "pause":true,"pause_gate":"answer-end","pause_text":"The answer covers three",
  "text":"-hour sessions."}]}'
send_browser 'Check operator output boundaries'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Consider the");'
send_browser '/model'
wait_for satisfied 'return document.getElementById("queue").textContent.includes("/model") &&
  ![...document.querySelectorAll("#messages article.user")].some(e => e.textContent.trim() === "/model");'
touch "$root/peer/reasoning-end"
wait_for satisfied 'return document.getElementById("messages").textContent.includes("The answer covers");'
send_browser '/status'
wait_for satisfied 'return document.getElementById("queue").textContent.includes("/status") &&
  ![...document.querySelectorAll("#messages article.user")].some(e => e.textContent.trim() === "/status");'
touch "$root/peer/answer-end"
output_boundaries='const entries = Array.from(document.querySelectorAll("#messages article"), e => e.textContent.trim());
  const reasoning = entries.findIndex(e => e.includes("Consider the three-hour session."));
  const answer = entries.findIndex(e => e.includes("The answer covers three-hour sessions."));
  return reasoning >= 0 && answer > reasoning+2 && entries[reasoning+1] === "/model" &&
    entries[answer-1].includes("Reasoning effort:") &&
    entries[answer+1] === "/status" && entries[answer+2].includes("Session ID");'
wait_for satisfied "$output_boundaries"
post "session/$session/refresh" '{}' >/dev/null
wait_for satisfied "$output_boundaries"
[[ $(requests) == 10 ]]

complete_browser() {
  local element
  element=$(post "session/$session/element" '{"using":"css selector","value":"#prompt"}' |
    jq -er '.value["element-6066-11e4-a52e-4f735466cecf"]')
  post "session/$session/element/$element/value" '{"text":"/"}' >/dev/null
  wait_for satisfied 'return document.getElementById("completion-ghost").textContent.length > 0;'
  post "session/$session/element/$element/value" "$(jq -nc --arg input "${1:1}" '{text: ($input + "\uE004")}')" >/dev/null
}
complete_browser '/model gpt-6-a'
wait_for satisfied 'return document.getElementById("prompt").value === "/model gpt-6-astra";'
send_browser '/reasoning'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Reasoning efforts advertised for gpt-5.6-luna:");'
wait_for satisfied 'const settings = [...document.querySelectorAll("#messages article")].filter(e =>
  e.textContent.includes("Current:") && e.textContent.includes("Reasoning effort:"));
  return settings.length === 2 && settings.every(e => {
    const summary = e.querySelector(".body > p");
    return !e.querySelector("h1,h2,h3,.copy") && summary?.querySelectorAll("br").length === 1 &&
      summary.textContent.includes("Current:") && summary.textContent.includes("Reasoning effort:");
  });'
complete_browser '/r hi'
wait_for satisfied 'return document.getElementById("prompt").value === "/r high";'

send_browser '/browser_shell'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Browser shell access is off.");'
terminal_disabled='document.getElementById("plus").click();
  return [...document.querySelectorAll("#completions button")].some(button =>
    button.textContent.includes("Open terminal") && button.disabled);'
wait_for satisfied "$terminal_disabled"
send_browser '/browser_shell on'
wait_for satisfied 'const panel = document.getElementById("terminal-panel");
  if (!panel.querySelector("iframe")) document.getElementById("prompt").dispatchEvent(
    new KeyboardEvent("keydown", {code: "Backquote", ctrlKey: true, bubbles: true}));
  return panel.querySelector("iframe")?.contentDocument?.getElementById("terminal-status")?.textContent === "Connected";'
send_browser '/browser_shell off'
wait_for satisfied 'return !document.querySelector("#terminal-panel iframe") &&
  document.getElementById("connection").textContent === "Connected";'
wait_for satisfied "$terminal_disabled"
[[ $(requests) == 10 ]]

printf -v error_padding 'browser diagnostic %048d\n' {1..80}
plan "$(jq -nc --arg detail "Insufficient credits"$'\n'"$error_padding"'END OF BROWSER DETAIL' \
  '{plan:[{http_status:402,error_code:"402",error:$detail,error_request_id:"req_browser_credits"}]}')"
send_browser 'Exercise the provider HTTP failure'
provider_failure='const feed = document.getElementById("messages");
  const cards = [...feed.querySelectorAll(".feed-card")].filter(card =>
    card.querySelector(".feed-label")?.textContent === "Turn failed (HTTP 402)");
  const details = cards[0]?.querySelector(".body");
  const body = details?.textContent || "";
  return cards.length === 1 && cards[0].dataset.tone === "error" &&
    /^\d{6}/.test(cards[0].closest("article").querySelector(".feed-timestamp")?.textContent || "") &&
    [...details.querySelectorAll("pre code")].some(code =>
      code.textContent.includes("Insufficient credits") &&
      code.textContent.includes("END OF BROWSER DETAIL")) &&
    !details.querySelector("blockquote") &&
    body.includes("Insufficient credits") && body.includes("END OF BROWSER DETAIL") &&
    body.split("browser diagnostic").length === 81 &&
    body.split("req_browser_credits").length === 2 &&
    feed.textContent.split("Turn failed").length === 2 &&
    !feed.textContent.includes("Request failed");'
wait_for satisfied "$provider_failure"
[[ $(requests) == 11 ]]

plan '{"plan":[{"error":"Provider security incident","error_code":"cyber_notice","error_event":"response.failed","error_request_id":"req_browser_policy"},"Security diagnostic fixture completed"]}'
send_browser 'Exercise a provider security notice'
security_notice='const feed = document.getElementById("messages");
  const cards = [...feed.querySelectorAll(".feed-card")].filter(card =>
    card.querySelector(".feed-label")?.textContent === "Security notice");
  const body = cards[0]?.querySelector(".body")?.textContent || "";
  return cards.length === 1 && cards[0].dataset.tone === "warning" &&
    body.split("Provider security incident").length === 2 &&
    body.includes("req_browser_policy") &&
    !feed.textContent.includes("CAI automatic policy diagnostic") &&
    feed.textContent.includes("Security diagnostic fixture completed");'
wait_for satisfied "$security_notice"
wait_for satisfied "$provider_failure"
post "session/$session/refresh" '{}' >/dev/null
wait_for satisfied "$provider_failure"
wait_for satisfied "$security_notice"
[[ $(requests) == 13 ]]

plan '{"plan":[{"output_items":[{"type":"compaction","id":"cmp_browser","encrypted_content":"BROWSER_CONTEXT"}]}]}'
send_browser '/compact'
wait_for satisfied 'const cards = [...document.querySelectorAll("#messages .feed-card[data-tone=info]")];
  return ["Compacting context", "Context compacted"].every(label =>
    cards.some(card => card.querySelector(".feed-label")?.textContent === label));'

before=$(requests)
plan '{"plan":["Browser old answer","Browser replacement answer"]}'
send_browser $'Old browser prompt €\nsecond line'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Browser old answer");'
send_browser '/revert_last'
wait_for satisfied 'const prompt = document.getElementById("prompt");
  const feed = document.getElementById("messages").textContent;
  return document.getElementById("connection").textContent === "Connected" &&
    !prompt.readOnly && prompt.value === "Old browser prompt €\nsecond line" &&
    !feed.includes("Browser old answer") && feed.includes("restored draft");'
[[ $(requests) == $((before+1)) ]]
send_browser 'Edited browser prompt'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Browser replacement answer");'
[[ $(requests) == $((before+2)) ]]
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" 'Edited browser prompt'
absent "$root/request" 'Old browser prompt'
absent "$root/request" 'Browser old answer'

before=$(requests)
plan '{"plan":[{"pause":true,"pause_text":"In-flight browser answer\n\n"},"Browser edited active answer","Browser queued answer"]}'
send_browser 'In-flight browser prompt'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("In-flight browser answer");'
send_browser 'Later browser prompt'
wait_for satisfied 'return document.getElementById("queue").textContent.includes("Later browser prompt");'
send_browser '/revert_last'
wait_for satisfied 'const prompt = document.getElementById("prompt");
  const feed = document.getElementById("messages").textContent;
  return document.getElementById("connection").textContent === "Connected" &&
    !prompt.readOnly && prompt.value === "In-flight browser prompt" &&
    !feed.includes("In-flight browser answer") &&
    document.getElementById("queue").textContent.includes("Later browser prompt");'
[[ $(requests) == $((before+1)) ]]
release
send_browser 'Second edited browser prompt'
wait_for satisfied 'return document.getElementById("messages").textContent.includes("Browser queued answer");'
[[ $(requests) == $((before+3)) ]]
sed -n "$((before + 2))p" "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" 'Second edited browser prompt'
absent "$root/request" 'Later browser prompt'
absent "$root/request" 'In-flight browser prompt'

plan '{"mcp":{"forms":{"elicitation":{"mode":"form","message":"Review <b>literal</b> form",
       "requestedSchema":{"type":"object","required":["user.name","approved","tags"],"properties":{
         "user.name":{"type":"string","title":"Name","minLength":3},
         "approved":{"type":"boolean","title":"Enabled","default":false},
         "tags":{"type":"array","title":"Tags","items":{"type":"string","enum":["alpha","beta"]},"default":["beta"]}}}}}},
       "plan":[{"tool":"mcp_5_forms_echo","arguments":{"text":"browser form"}},"Reviewed form completed"]}'
send_browser 'Open an MCP form'
wait_for satisfied 'return [...document.querySelectorAll("#request-list button")].some(b => b.textContent === "Form · forms");'
evaluate 'const input = document.getElementById("prompt"); input.value = "Unsubmitted browser draft";
  input.dispatchEvent(new Event("input", {bubbles:true}));
  document.querySelector("#request-list button").click();' >/dev/null
wait_for satisfied 'const preview = document.getElementById("request-message");
  return preview.textContent === "Review <b>literal</b> form" && !preview.querySelector("b");'
form_submit() {
  local value
  value=$(jq -nc --arg value "$1" '$value')
  evaluate "const input = document.querySelector('#request-fields textarea'); input.value = $value;
    input.dispatchEvent(new Event('input',{bubbles:true}));
    document.querySelector('#request-actions button').click();" >/dev/null
}
form_submit Al
wait_for satisfied 'return document.getElementById("request-fields").textContent.includes("Text length is outside the requested range");'
jq -es 'all(.[]; .request.params.inputResponses? == null)' "$root/peer/mcp_requests.jsonl" >/dev/null
form_submit Ada
wait_for satisfied 'return document.getElementById("request-form").hidden &&
  document.getElementById("prompt").value === "Unsubmitted browser draft" &&
  document.getElementById("messages").textContent.includes("Reviewed form completed");'
jq -es 'any(.[]; .request.params.inputResponses.approval? ==
  {action:"accept",content:{"user.name":"Ada",approved:false,tags:["beta"]}})' \
  "$root/peer/mcp_requests.jsonl" >/dev/null

send_browser '/p siwc'
wait_for satisfied 'return [...document.querySelectorAll("#request-list button")].some(
  b => b.textContent === "Approval · Change provider");'
evaluate 'document.querySelector("#request-list button").click();' >/dev/null
wait_for satisfied 'const message = document.getElementById("request-message").textContent;
  const buttons = [...document.querySelectorAll("#request-actions button")];
  return message.includes("Switch from custom to siwc?") &&
    message.includes("Continuation IDs, encrypted reasoning") &&
    buttons.map(button => button.textContent).join("/") === "No/Yes";'
evaluate 'document.querySelector("#request-actions button").click();' >/dev/null
wait_for satisfied 'return document.getElementById("request-form").hidden &&
  document.getElementById("messages").textContent.includes("Provider kept.");'
