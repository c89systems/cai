#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start
export CAI_TEST_TERMINAL_STDERR=1
export SHELL="$root/user shell" CAI_TEST_SHELL_LAUNCHES="$root/launches"
export CAI_TEST_BACKGROUND_PID="$root/background-pid"
cat >"$SHELL" <<'SH'
#!/bin/sh
if [ "$1" != -i ]; then exec /bin/sh "$@"; fi
test -t 0 && test -t 1 || exit 77
stty -a | grep -E '(^|[;[:space:]])icanon([;[:space:]]|$)' >/dev/null || exit 78
printf x >>"$CAI_TEST_SHELL_LAUNCHES"
printf 'SHELL_HANDOFF_READY\n'
exec /bin/sh -i
SH
chmod 700 "$SHELL"
canonical() { [[ -s "$term/tty" && $(cut -d' ' -f1 "$term/tty") == "$1" ]]; }
shell_ready() {
  local flags foreground application
  [[ -s "$term/tty" ]] || return 1
  read -r flags foreground application <"$term/tty"
  # The child owns an inner controlling PTY. The outer terminal stays with
  # the attachment's raw relay, including while processing resize/input.
  [[ "$flags" == 0 && "$foreground" -gt 0 && "$foreground" == "$application" ]]
}
terminal_start -N
send '/shell\r'; expect SHELL_HANDOFF_READY; wait_for shell_ready
resize 48
send 'stty size; touch ../normal-permissions; printf SHARED_TERMINAL_OUTPUT; exit\r'
expect 'Shell exited 0.'; wait_for canonical 0
expect '30 48'
[[ -f "$root/normal-permissions" && $(requests) == 0 ]]
plan '{"plan":["POST HANDOFF ANSWER\n\nword word word word word word word word word word word word word word word word word word word word\n\n"]}'
send 'continue after the handoff\r'; expect 'POST HANDOFF ANSWER'; expect 'Worked for'
absent "$root/peer/requests.jsonl" SHARED_TERMINAL_OUTPUT
absent "$root/peer/requests.jsonl" '<user_shell_command>'
# Ctrl-C reaches the foreground job on the terminal and leaves its shell
# usable; it does not cancel CAI or leak a sleeping command.
send '!sh\r'; expect SHELL_HANDOFF_READY
send 'printf INTERRUPT_READY; sleep 60\r'; expect INTERRUPT_READY
send '\003'; expect '$'
send 'printf AFTER_INTERRUPT; exit\r'; expect 'Shell exited 0.'
send '\022/shell\r'; expect '/shell'; wait_for canonical 0
[[ $(wc -c <"$root/launches") == 2 ]]
send '\r'; expect SHELL_HANDOFF_READY; wait_for shell_ready
send 'exit 7\r'; expect 'Shell exited 7.'; wait_for canonical 0
send '\025!sh\r'; expect SHELL_HANDOFF_READY; wait_for shell_ready
send 'kill -KILL $$\r'; expect 'Shell exited 137.'; wait_for canonical 0
send '!sh\r'; expect SHELL_HANDOFF_READY
send 'exit 137\r'; expect 'Shell exited 137.'
plan '{"plan":[{"text":"BusyHandoffDone","pause":true}]}'
send 'busy turn\r'; expect 'STREAM in flight'
count=$(wc -c <"$root/launches")
send '/shell\r'; expect 'Q 1. /shell'
send '\033e'; expect_prompt /shell
send '\025/shellshare\r'; expect 'Q 1. /shellshare'
send '\033e'; expect_prompt /shellshare
send '\025!sh+\t'; expect_prompt '!sh+'
send '\r'; expect 'Q 1. !sh+'
send '\033\r'
# Promotion cannot change a turn-only command's policy. An unchanged queue
# need not redraw; the existing Q entry remains until the active turn ends.
wait_for has "$term/text" 'Q 1. !sh+'
[[ $(wc -c <"$root/launches") == "$count" ]]
release; expect BusyHandoffDone
expect SHELL_HANDOFF_READY # Shared handoff owns a child PTY, not the outer TTY.
send 'exit\r'; expect 'Shell exited 0.'; wait_for canonical 0
send '!sh\r'; expect SHELL_HANDOFF_READY
send 'sleep 60 & echo $! > "$CAI_TEST_BACKGROUND_PID"; exit\r'
expect 'Shell exited 0.'
if [[ -s "$root/background-pid" ]]; then kill "$(cat "$root/background-pid")" 2>/dev/null || true; fi
terminal_close
export SHELL="$root/missing; touch injected"
terminal_start -N
send '/shell\r'; expect 'Workspace shell launch or I/O failed'; [[ ! -e "$work/injected" ]]
terminal_close
export PS1='FALLBACK_SHELL_READY> '
for fallback in unset empty; do
  if [[ "$fallback" == unset ]]; then unset SHELL; else export SHELL=; fi
  terminal_start -N
  send '!sh\r'; expect 'FALLBACK_SHELL_READY>'; wait_for shell_ready
  send 'touch fallback-shell; exit\r'; expect 'Shell exited 0.'; wait_for canonical 0; [[ -f "$work/fallback-shell" ]]
  rm "$work/fallback-shell"; terminal_close
done
for command in /shell '!sh' /shellshare '!sh+'; do
  printf '%s\n/quit\n' "$command" | "${base[@]}" >"$root/stdout" 2>"$root/stderr"
  cat "$root/stdout" "$root/stderr" >"$root/combined"
  contains "$root/combined" 'interactive shell requires terminal input and output'
done
logs
jq -se 'any(.[]; .event == "command_input" and .msg == "/shell")' "$root/logs.jsonl" >/dev/null
