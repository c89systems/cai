#!/usr/bin/env bash
# Observe the main terminal grid after pager and shell handoffs.
cli_fixture_parent=$(realpath "$(dirname "$0")/../build")
source "$(dirname "$0")/cli_test_common.sh"
peer_start
unset TMUX TMUX_PANE
cd "$root"
tmux_run() { "$CAI_TEST_TMUX" -S pager.sock -f /dev/null "$@"; }
finish() {
  local result=$?
  tmux_run kill-server >/dev/null 2>&1 || true
  cleanup "$result"
}
trap finish EXIT
export LOG_LEVEL=error
mkdir "$root/bin"
cat >"$root/bin/less" <<'SH'
#!/bin/sh
printf '\033[?1049hEXTERNAL PAGER\n'
IFS= read -r reply
printf '\033[?1049l'
SH
chmod 700 "$root/bin/less"
cat >"$root/bin/handoff-shell" <<'SH'
#!/bin/sh
export PS1='HANDOFF-SHELL> '
exec /bin/sh -i
SH
chmod 700 "$root/bin/handoff-shell"
{
  printf '#!/usr/bin/env bash\nexec '
  printf '%q ' /usr/bin/env "PATH=$root/bin:$PATH" "SHELL=$root/bin/handoff-shell" \
    "${base[@]}" -N --runtime-dir "$root/run"
  printf '\n'
} >"$root/runner"
tmux_run new-session -d -s pager -x 111 -y 25 cat
tmux_run set-option -g status off
tmux_run set-option -g remain-on-exit on
tmux_run respawn-pane -k -t pager:0.0 "exec bash '$root/runner'"
visible() {
  tmux_run capture-pane -pt pager:0.0 >"$root/screen"
  has "$root/screen" "$1"
}
check_return_gap() {
  local before=$1 notice=$2 max_blank=$3
  # Allow the rows left by the rebuilt prompt frame. A separator before the
  # handoff notice would add two more rows.
  awk -v before="$before" -v notice="$notice" -v max="$max_blank" '
      index($0, before) {start = NR}
      index($0, notice) && start {finish = NR}
      END {exit !(finish > start && finish - start - 1 <= max)}
    ' "$root/screen" || {
    cat "$root/screen" >&2
    fail "Too much space before '$notice'"
  }
}
wait_for visible 'Send /help for usage.'
for mode in native external; do
  if [[ $mode == native ]]; then
    tmux_run send-keys -t pager:0.0 $'\u2003 /help -p \u00a0' Enter
    wait_for visible 'Enter a prompt to start a turn.'
    tmux_run send-keys -t pager:0.0 q
    wait_for visible 'Pager closed.'
    check_return_gap '/help -p' 'Pager closed.' 4
  else
    tmux_run send-keys -t pager:0.0 '/log less' Enter
    wait_for visible 'EXTERNAL PAGER'
    tmux_run send-keys -t pager:0.0 q Enter
    wait_for visible 'Pager exited 0.'
    check_return_gap '/log less' 'Pager exited 0.' 4
  fi
  wait_for visible 'Send /help for usage.'
  awk '/^! (Session ready|Ready)[.] Send \/help for usage[.]$/ {status++}
       /^\+ gpt-5[.]6-luna / {model++}
       /^> *$/ {prompt++}
       END {exit !(status == 1 && model == 1 && prompt == 1)}' "$root/screen" || {
    cat "$root/screen" >&2; fail "Expected one prompt frame after the $mode pager";
  }
done
tmux_run send-keys -t pager:0.0 M-s
wait_for visible 'HANDOFF-SHELL>'
tmux_run send-keys -t pager:0.0 exit Enter
wait_for visible 'Shell exited 0.'
check_return_gap 'HANDOFF-SHELL> exit' 'Shell exited 0.' 3
tmux_run send-keys -t pager:0.0 $'\u2003 /quit \u00a0' Enter
pane_dead() { [[ $(tmux_run display-message -pt pager:0.0 '#{pane_dead}') == 1 ]]; }
wait_for pane_dead
[[ $(tmux_run display-message -pt pager:0.0 '#{pane_dead_status}') == 0 ]]
visible 'Goodbye.'
[[ $(requests) == 0 ]]
