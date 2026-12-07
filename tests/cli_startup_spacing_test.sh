#!/usr/bin/env bash
# Assert actual terminal rows and retained shell output.
source "$(dirname "$0")/cli_test_common.sh"
host=$(realpath "$1")
peer_start
# This fixture isolates banner/prompt spacing. Policy-notice placement is
# covered by the replay regression, and should not add another block here.
export LOG_LEVEL=error
plan '{"plan":["REPLAY READY"]}'
run -Nni $'STARTUP_USER\n\nSTARTUP_CONTINUED'; ok
run --list-all; ok
session=$(awk 'NF {print $1; exit}' "$root/stdout")
unset TMUX TMUX_PANE
cd "$root"
tmux_run() { "$CAI_TEST_TMUX" -S spacing.sock -f /dev/null "$@"; }
finish() {
  local status=$?
  tmux_run kill-server >/dev/null 2>&1 || true
  cleanup "$status"
}
trap finish EXIT
height=25
for mode in shell banner unterminated-banner; do
  program="$cli"
  first_startup_row=
  second_startup_row=
  unset CAI_TEST_APP_BANNER CAI_TEST_APP_INTRODUCTION
  if [[ "$mode" != shell ]]; then
    program="$host"
    export CAI_TEST_APP_BANNER=$'HOST STARTUP BANNER\n'
    export CAI_TEST_APP_INTRODUCTION='**HOST INTRODUCTION**'
    first_startup_row='HOST STARTUP BANNER'
    second_startup_row='HOST INTRODUCTION'
    if [[ "$mode" == unterminated-banner ]]; then
      export CAI_TEST_APP_BANNER='HOST STARTUP BANNER: '
      first_startup_row='HOST STARTUP BANNER: HOST INTRODUCTION'
      second_startup_row=
    fi
  fi
  {
    printf '#!/usr/bin/env bash\nset -euo pipefail\n'
    printf "printf 'SHELL PROMPT cai\\r\\n'\n"
    printf 'exec '; printf '%q ' "$program" "${base[@]:1}" --resume "$session"; printf '\n'
  } >"$root/runner"
  tmux_run new-session -d -s spacing -x 100 -y "$height" cat
  tmux_run set-option -g status off
  tmux_run set-option -g remain-on-exit on
  tmux_run respawn-pane -k -t spacing:0.0 "exec bash '$root/runner'"
  ready() {
    tmux_run capture-pane -p -S - -t spacing:0.0 >"$root/screen"
    # The sticky greeting may already have advanced to the idle status. This
    # fixture tests rendered rows; the completed replay body is its boundary.
    grep -Fq 'REPLAY READY' "$root/screen" &&
      tail -n 1 "$root/screen" | grep -Eq '^>[[:space:]]*$'
  }
  wait_for ready
  awk -v first="$first_startup_row" -v second="$second_startup_row" \
      -v gap="$((height + 1))" '
    $0 == "SHELL PROMPT cai" {shell=NR}
    shell && NR==shell+1 && $0!=first {exit 1}
    shell && NR==shell+2 && $0!=second {exit 1}
    /^> STARTUP_USER$/ {
      found=1
      if (!shell || NR-shell != gap) exit 1
      if (getline <= 0 || $0 != ">") exit 1
      if (getline <= 0 || $0 != "> STARTUP_CONTINUED") exit 1
    }
    END {if (!found) exit 1}' "$root/screen" || {
      cat "$root/screen" >&2; fail 'Unexpected startup text or replay placement';
    }
  tmux_run send-keys -t spacing:0.0 /quit Enter
  dead() { [[ $(tmux_run display-message -p -t spacing:0.0 '#{pane_dead}') == 1 ]]; }
  wait_for dead
  [[ $(tmux_run display-message -p -t spacing:0.0 '#{pane_dead_status}') == 0 ]]
  tmux_run kill-server
done
