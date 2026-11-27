#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
protocol=${1:-responses}
peer_start
printf '[client]\napi_protocol=%s\n' "$protocol" >"$root/protocol.ini"
base+=(--config "$root/protocol.ini")
logdir="$root/"'session_logs [chosen] `literal`|tail'
base+=(--log-dir "$logdir")
logs() { cat "$logdir"/*.log >"$root/logs.jsonl"; }
width=240
expect_log() {
  local expected="$logdir/$1.log"
  send '/log\r'; expect "$expected"
  [[ -f "$expected" ]]
}
chat=false
[[ "$protocol" != chat_completions ]] || chat=true
plan "$(jq -n --argjson chat "$chat" '{chat:$chat,plan:["ID FIRST"]}')"
terminal_start -N
initial=$(current_session_id)
expect_log "$initial"
send '/status\r'; expect 'Session ID'; expect 'Last response ID'; expect 'Not available'; expect_table 2 "$logdir/$initial.log"; expect 'Use /tools'
prompt 'first response' 'ID FIRST'
run --list-all; ok
id=$(awk 'NR==1 {print $1}' "$root/stdout")
run --export "$id"; ok
exported="$root/data/cai/exports/$id/$id.jsonl"
response=$(jq -r 'select(.record_type == "commit") | .state.metadata.previous_response_id' "$exported")
[[ -n "$response" && "$response" != null ]]
before=$(requests)
send '/status\r'; expect "$id"; expect "$response"; expect 'Use /tools'
[[ $(requests) == "$before" ]]
plan "$(jq -n --argjson chat "$chat" '{chat:$chat,plan:[{pause:true,pause_text:"",text:"ID SECOND"}]}')"
send 'second response\r'; wait_for request_count_is "$((before+1))"
expect_log "$id"
send '/status\r'; expect "$id"; expect "$response"; expect 'Use /tools'
release; expect_turn "$send_offset" 'ID SECOND'
terminal_close
run --export "$id"; ok
latest=$(jq -r 'select(.record_type == "commit") | .state.metadata.previous_response_id' "$exported")
[[ -n "$latest" && "$latest" != null ]]
if [[ "$chat" == false ]]; then [[ "$latest" != "$response" ]]; fi
before=$(requests)
terminal_start --resume "$id"
expect_log "$id"
send '/status\r'; expect "$id"; expect "$latest"; expect 'Use /tools'
send '/new\r'; expect 'New session'
new_id=$(current_session_id)
[[ "$new_id" != "$id" ]]
expect_log "$new_id"
send '/status\r'; expect 'Last response ID'; expect 'Not available'; expect 'Use /tools'
tail -c +$((send_feed_offset+1)) "$term/feed" >"$root/new-status"
absent "$root/new-status" "$id"
absent "$root/new-status" "$latest"
[[ $(requests) == "$before" ]]
terminal_close
