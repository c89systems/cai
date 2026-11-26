#!/usr/bin/env bash
# Observe the main terminal grid before and after an alternate-screen pager.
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
{
  printf '#!/usr/bin/env bash\nexec '
  printf '%q ' /usr/bin/env "PATH=$root/bin:$PATH" "${base[@]}" -N --runtime-dir "$root/run"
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
wait_for visible 'Send /help for usage.'
for mode in native external; do
  if [[ $mode == native ]]; then
    tmux_run send-keys -t pager:0.0 $'\u2003 /help -p \u00a0' Enter
    wait_for visible 'Enter a prompt to start a turn.'
    tmux_run send-keys -t pager:0.0 q
    wait_for visible 'Pager closed.'
  else
    tmux_run send-keys -t pager:0.0 '/log less' Enter
    wait_for visible 'EXTERNAL PAGER'
    tmux_run send-keys -t pager:0.0 q Enter
    wait_for visible 'Pager exited 0.'
  fi
  wait_for visible 'Send /help for usage.'
  awk '/^! (Session ready|Ready)[.] Send \/help for usage[.]$/ {status++}
       /^\+ gpt-5[.]6-luna / {model++}
       /^> *$/ {prompt++}
       END {exit !(status == 1 && model == 1 && prompt == 1)}' "$root/screen" || {
    cat "$root/screen" >&2; fail "Expected one prompt frame after the $mode pager";
  }
done
tmux_run send-keys -t pager:0.0 $'\u2003 /quit \u00a0' Enter
pane_dead() { [[ $(tmux_run display-message -pt pager:0.0 '#{pane_dead}') == 1 ]]; }
wait_for pane_dead
[[ $(tmux_run display-message -pt pager:0.0 '#{pane_dead_status}') == 0 ]]
visible 'Goodbye.'
[[ $(requests) == 0 ]]
