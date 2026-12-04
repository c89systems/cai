#!/usr/bin/env bash
# Leave room for Unix socket names even in the longer cross-build directories.
cli_fixture_parent=$(dirname "$(dirname "$(realpath "$1")")")
source "$(dirname "$0")/cli_test_common.sh"
peer_start
# Use the real managed terminal, not the fixture's usual --no-terminal.
base+=(--terminal)
export CAI_TEST_YOLO_SECRET=YOLO_ENV_ALLOWED
export XDG_FUTURE_CAI_TEST='unchanged-xdg-value'
printf 'YOLO_OUTSIDE_FILE\n' >"$root/outside"
report=$(jq -c . "$support/fixtures/review.json")
command='printf "HOME=%s XDG=%s EXTRA=%s SECRET=%s" "$HOME" "$XDG_CONFIG_HOME" "$XDG_FUTURE_CAI_TEST" "${CAI_TEST_YOLO_SECRET-unset}"'
if [[ $(uname -s) == Linux ]]; then
  mkdir -p "$HOME/.local/bin"
  printf '#!/bin/sh\nprintf "TERMINAL_PATH_VISIBLE\\n"\n' >"$HOME/.local/bin/terminal-path-probe"
  chmod 0700 "$HOME/.local/bin/terminal-path-probe"
  printf 'TERMINAL_OUTSIDE_FILE\n' >"$HOME/terminal-outside"
  export PATH="$HOME/.local/bin:$HOME:$PATH"
  network_namespace=$(readlink /proc/self/ns/net)
  command+='; terminal-path-probe; cat "$HOME/terminal-outside"; touch "$HOME/terminal-created"; touch "$HOME/.local/bin/created"; touch workspace-created; printf " NET_NS=%s" "$(readlink /proc/self/ns/net)"'
fi
for mode in false true; do
  rm -f "$root/created"
  plan "$(jq -n --arg command "$command" '{plan:[
    {tool:"exec_command",arguments:{cmd:$command,yield_time_ms:1000}},
    {tool:"read_file",arguments:{path:"../outside"}},
    {tool:"apply_patch",arguments:"*** Begin Patch\n*** Add File: ../created\n+YOLO_CREATED\n*** End Patch\n"},
    "YOLO FINISHED"]}')"
  policy=--no-yolo; [[ "$mode" == false ]] || policy=--yolo
  before=$(requests)
  run -Nni 'Check execution policy' "$policy"; ok
  logs
  [[ $(stdout_text) == 'YOLO FINISHED' ]]
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  contains "$root/request" "HOME=$HOME"
  contains "$root/request" "XDG=$XDG_CONFIG_HOME"
  contains "$root/request" 'EXTRA=unchanged-xdg-value'
  if [[ "$mode" == true ]]; then
    contains "$root/request" 'SECRET=YOLO_ENV_ALLOWED'
    contains "$root/request" 'YOLO_OUTSIDE_FILE'
    [[ $(cat "$root/created") == YOLO_CREATED ]]
    contains "$root/logs.jsonl" 'YOLO enabled'
    if [[ $(uname -s) == Linux ]]; then
      contains "$root/request" TERMINAL_OUTSIDE_FILE
      contains "$root/request" "NET_NS=$network_namespace"
      [[ -f "$root/terminal-created" && -f "$HOME/.local/bin/created" ]]
    fi
  else
    contains "$root/request" 'SECRET=unset'
    absent "$root/request" 'YOLO_OUTSIDE_FILE'
    [[ ! -e "$root/created" ]]
    contains "$root/logs.jsonl" 'Sandbox restrictions enabled'
    if [[ $(uname -s) == Linux ]]; then
      absent "$root/request" TERMINAL_OUTSIDE_FILE
      absent "$root/request" "NET_NS=$network_namespace"
      [[ ! -e "$root/terminal-created" && ! -e "$HOME/.local/bin/created" ]]
    fi
  fi
  if [[ $(uname -s) == Linux ]]; then
    contains "$root/request" TERMINAL_PATH_VISIBLE
    contains "$root/request" 'NET_NS=net:['
    [[ -f "$work/workspace-created" ]]
    rm "$work/workspace-created"
  fi
done
if [[ $(uname -s) == Linux ]]; then
  # Test a host service over real HTTP and check that sharing the network
  # still denies host filesystem access and filters the shell environment.
  rm "$root/terminal-created" "$HOME/.local/bin/created"
  printf '[terminal]\nallow_network = true\n' >"$root/network.ini"
  for case_name in full config_full config_override_off; do
    args=(--no-yolo)
    if [[ $case_name == full ]]; then
      args+=(--terminal-network full)
    else
      args+=(--config "$root/network.ini")
      if [[ $case_name == config_override_off ]]; then
        args+=(--terminal-network off)
      fi
    fi
    route="/terminal-network-$case_name"
    network_command="$command; curl --noproxy '*' -fsS --max-time 2 'http://localhost:$(cat "$root/peer/port")$route'"
    plan "$(jq -n --arg cmd "$network_command" '{plan:[
      {tool:"exec_command",arguments:{cmd:$cmd,yield_time_ms:3000}},
      "NETWORK CHECK DONE"]}')"
    # An explicit INI seeds a fresh agent repository.
    XDG_STATE_HOME="$root/net-state-$case_name" run -Nni 'Check terminal networking' "${args[@]}"; ok
    [[ $(stdout_text) == 'NETWORK CHECK DONE' ]]
    tail -1 "$root/peer/requests.jsonl" >"$root/request"
    contains "$root/request" 'SECRET=unset'
    absent "$root/request" TERMINAL_OUTSIDE_FILE
    [[ ! -e "$root/terminal-created" && ! -e "$HOME/.local/bin/created" ]]
    [[ -f "$work/workspace-created" ]]
    rm "$work/workspace-created"
    if [[ $case_name == config_override_off ]]; then
      absent "$root/peer/gets" "$route"
      absent "$root/request" "NET_NS=$network_namespace"
    else
      contains "$root/peer/gets" "$route"
      contains "$root/request" "NET_NS=$network_namespace"
    fi
  done
  before=$(requests)
  run -Nni 'Reject an unsupported network policy' --terminal-network relay; bad
  has "$root/stderr" '--terminal-network requires off or full'
  [[ $(requests) == "$before" ]]

  terminal_start -N --runtime-dir "$root/run" --no-yolo --terminal-network full
  send '/status\r'; expect 'Terminal network'; expect_table 2 Full
  send '/yolo on\r'; expect 'YOLO enabled'
  send '/yolo off\r'; expect 'YOLO disabled'
  send '/status\r'; expect_table 2 Restricted; expect_table 2 Full
  network_command="curl --noproxy '*' -fsS --max-time 2 'http://localhost:$(cat "$root/peer/port")/after-yolo'"
  plan "$(jq -n --arg cmd "$network_command" '{plan:[
    {tool:"exec_command",arguments:{cmd:$cmd,yield_time_ms:3000}},
    "AFTER YOLO DONE"]}')"
  prompt 'Check networking after turning off YOLO' 'AFTER YOLO DONE'
  contains "$root/peer/gets" /after-yolo
  terminal_close

  export CAI_BWRAP_PATH="$root/missing-bwrap"
  before=$(requests)
  run -Nni 'Must fail before requesting a turn' --no-yolo; bad
  wait_for has "$root/stderr" 'Install bwrap, provide an absolute CAI_BWRAP_PATH outside the workspace, or enable YOLO.'
  [[ $(requests) == "$before" ]]
  plan '{"plan":["YOLO WORKS WITHOUT BWRAP"]}'
  run -Nni 'Run without a sandbox' --yolo; ok
  [[ $(stdout_text) == 'YOLO WORKS WITHOUT BWRAP' ]]
  unset CAI_BWRAP_PATH

  # Hide the installed launchers in a private mount namespace. A program
  # named bwrap on the workspace's PATH must not be used as a fallback.
  printf '#!/bin/sh\ntouch "%s"\n' "$root/path-bwrap-ran" >"$work/bwrap"
  chmod 0700 "$work/bwrap"
  sandbox=(--ro-bind / / --bind "$root" "$root" --dev /dev --proc /proc)
  system_bwrap=
  for candidate in /usr/bin/bwrap /bin/bwrap /usr/local/bin/bwrap; do
    if [[ -x "$candidate" ]]; then
      system_bwrap=${system_bwrap:-$candidate}
      sandbox+=(--ro-bind /dev/null "$candidate")
    fi
  done
  before=$(requests)
  rc=0
  PATH="$work:$PATH" "$system_bwrap" "${sandbox[@]}" -- "${base[@]}" \
    --runtime-dir "$root/run" -Nni 'Require the installed helper' --no-yolo >"$root/stdout" 2>"$root/stderr" || rc=$?
  bad
  has "$root/stderr" 'Install bwrap, provide an absolute CAI_BWRAP_PATH outside the workspace, or enable YOLO.'
  [[ $(requests) == "$before" && ! -e "$root/path-bwrap-ran" ]]

  export CAI_BWRAP_PATH="$root/provided-bwrap"
  printf '#!/bin/sh\nprintf "OVERRIDE_HELPER_STARTED\\n" >&2\nexec "%s" "$@"\n' \
    "$system_bwrap" >"$CAI_BWRAP_PATH"
  chmod 0700 "$CAI_BWRAP_PATH"
  mkdir "$work/override-subdir"
  sandbox_command='{"plan":[{"tool":"exec_command","arguments":{"cmd":"touch override-command-ran","workdir":"override-subdir","yield_time_ms":1000}},"OVERRIDE DONE"]}'
  plan "$sandbox_command"
  run -Nni 'Use the provided sandbox' --no-yolo; ok
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  contains "$root/request" OVERRIDE_HELPER_STARTED
  [[ -f "$work/override-subdir/override-command-ran" ]]
  rm "$work/override-subdir/override-command-ran"

  printf '#!/bin/sh\nprintf "OVERRIDE_HELPER_REJECTED\\n" >&2\nexit 73\n' >"$CAI_BWRAP_PATH"
  plan "$sandbox_command"
  run -Nni 'Reject the failed sandbox setup' --no-yolo; ok
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  contains "$root/request" OVERRIDE_HELPER_REJECTED
  [[ ! -e "$work/override-subdir/override-command-ran" ]]
  unset CAI_BWRAP_PATH
fi
# Runtime-created reviewer and the manual review child inherit the same policy.
plan "$(jq -n --arg report "$report" '{plan:[
  {tool:"run_review",arguments:{instructions:"Inspect the fixture"}},
  {tool:"read_file",arguments:{path:"../outside"}},$report,"CHILD DONE"]}')"
run -Nni 'Delegate the fixture review' --yolo; ok
tail -2 "$root/peer/requests.jsonl" >"$root/reviewer-requests"
contains "$root/reviewer-requests" 'YOLO_OUTSIDE_FILE'
plan "$(jq -n --arg report "$report" '{plan:[{tool:"read_file",arguments:{path:"../outside"}},$report]}')"
terminal_start -N --yolo
send '/review Inspect the fixture\r'; expect 'Fix parser'; expect 'Worked for'
tail -1 "$root/peer/requests.jsonl" >"$root/manual-review"
contains "$root/manual-review" 'YOLO_OUTSIDE_FILE'
send '/status\r'; expect 'YOLO (unrestricted)'
terminal_close
