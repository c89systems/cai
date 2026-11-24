#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
protocol=${1:-responses}
scenario=${2:-process}
peer_start
base+=(--terminal)
printf '[client]\napi_protocol=%s\n[terminal]\nyield_time_ms=0\n' "$protocol" >"$root/wait.ini"
base+=(--config "$root/wait.ini")
chat=false; [[ "$protocol" != chat_completions ]] || chat=true
busy_receipt_layout() {
  without_dtg "$term/feed" | awk '
    /^\* Busy command not started$/ {
      if (getline <= 0 || $0 !~ /^  The requested command was not started\. A command is still running\.$/) exit 1
      if (getline <= 0 || $0 !~ /^  Active handle: terminal-1\. Use write_stdin to poll or terminate it\.$/) exit 1
      if (getline <= 0 || $0 !~ /^  Active command:$/) exit 1
      if (getline <= 0 || $0 !~ /^[[:space:]]*$/) exit 1
      if (getline <= 0 || $0 !~ /^[[:space:]]*>[[:space:]]+stty -echo; read line;/) exit 1
      found = 1
    }
    END { if (!found) exit 1 }
  '
}
if [[ "$scenario" == process ]]; then
terminal_start -N
send '/yield_time_ms\r'; expect 'Foreground commands:'
send '/bg\r'; expect '10000 ms'
send '/yield_time_ms 250\r'; expect '250 ms'
send '/background\r'; expect '250 ms'
send '/fg\r'; expect 'Foreground commands:'
send '/background\r'; expect '10000 ms'
send '/yield_time_ms -1\r'; expect '0..30000'
send '/yield_time_ms\r'; expect '10000 ms'
plan "$(jq -nc --argjson chat "$chat" '{chat:$chat,plan:[
  {tool:"exec_command",arguments:{cmd:"stty -echo; read line; printf COMMAND_FINISHED:%s \"$line\"",tty:true,yield_time_ms:0}},
  {tool:"exec_command",arguments:{cmd:"touch must-not-run",yield_time_ms:0}},
  {tool:"write_stdin",arguments:{session_id:"terminal-1",chars:"ok\n",yield_time_ms:1000}},
  {tool:"exec_command",arguments:{cmd:"test ! -t 0 && test ! -t 1 && test ! -t 2 && { read line || printf PIPE_EOF; }; printf PIPE_STDERR >&2",yield_time_ms:1000}},
  "COMMAND TURN COMPLETE"]}')"
prompt 'exercise the single process' 'COMMAND TURN COMPLETE'
busy_receipt_layout
contains "$term/text" 'COMMAND_FINISHED:ok'
contains "$term/text" PIPE_EOF
contains "$term/text" PIPE_STDERR
absent "$term/text" '"accepted"'
absent "$term/text" '* Failed exec_command'
[[ ! -e "$work/must-not-run" ]]
id=$(current_session_id)
terminal_close
logs
jq -se '([.[]|select(.event=="terminal_command_started")][0].tool_call_id) as $origin |
  ([.[]|select(.event=="terminal_command_started")]|length)==2 and
  any(.[]; .event=="terminal_output" and (.msg|contains("COMMAND_FINISHED")) and .tool_call_id==$origin) and
  any(.[]; .event=="terminal_output" and (.msg|contains("PIPE_EOF")))' "$root/logs.jsonl" >/dev/null
before=$(requests)
terminal_start --resume "$id"
expect 'Session resumed.'
busy_receipt_layout
contains "$term/text" 'COMMAND_FINISHED:ok'
absent "$term/text" '"accepted"'
[[ $(without_dtg "$term/text" | grep -Ec '\* Ran .* \([0-9hms]+\)') == 2 ]]
without_dtg "$term/feed" | awk '
  /^\* Busy command not started$/ { busy = NR }
  /^\* Ran stty .* \(/ { heading = NR }
  /^COMMAND_FINISHED:ok$/ { output = NR }
  END { exit !(busy && busy < heading && heading + 1 == output) }
'
terminal_close
[[ $(requests) == "$before" ]]
exit 0
fi
[[ "$scenario" == foreground ]] || fail "Unknown scenario: $scenario"
# Foreground keeps inference blocked while allowing UI progress and Escape.
mkfifo "$work/gate"
printf 'printf FG_PROGRESS\nread x < gate\nprintf FG_DONE\n' >"$work/foreground.sh"
printf 'printf FG_CANCEL\nread x < gate\n' >"$work/cancel.sh"
plan "$(jq -nc --argjson chat "$chat" '{chat:$chat,plan:[
 {tool:"exec_command",arguments:{cmd:"sh foreground.sh",yield_time_ms:0}},
 "FOREGROUND TURN COMPLETE"]}')"
terminal_start -N --foreground
before=$(requests)
send 'exercise foreground completion\r'; expect FG_PROGRESS
[[ $(requests) == $((before+1)) ]]
printf 'go\n' >"$work/gate"
expect 'FOREGROUND TURN COMPLETE'; expect 'Worked for'
contains "$term/text" FG_DONE
[[ $(grep -o FG_PROGRESS "$term/feed" | wc -l) == 1 ]]
[[ $(grep -o FG_DONE "$term/feed" | wc -l) == 1 ]]
plan "$(jq -nc --argjson chat "$chat" '{chat:$chat,plan:[
 {tool:"exec_command",arguments:{cmd:"sh cancel.sh",yield_time_ms:0}},
 "UNWANTED CONTINUATION"]}')"
send 'exercise foreground cancellation\r'; expect FG_CANCEL
send '\033'; expect 'Turn stopped.'
absent "$term/text" 'UNWANTED CONTINUATION'
plan "$(jq -nc --argjson chat "$chat" '{chat:$chat,plan:[
 {tool:"exec_command",arguments:{cmd:"printf AFTER_CANCEL",yield_time_ms:0}},
 "RECOVERED TURN COMPLETE"]}')"
prompt 'continue after cancellation' 'RECOVERED TURN COMPLETE'
contains "$term/text" AFTER_CANCEL
id=$(current_session_id)
terminal_close
before=$(requests)
terminal_start --resume "$id"
expect 'RECOVERED TURN COMPLETE'
[[ $(grep -o FG_PROGRESS "$term/feed" | wc -l) == 1 ]]
[[ $(grep -o FG_DONE "$term/feed" | wc -l) == 1 ]]
terminal_close
[[ $(requests) == "$before" ]]
