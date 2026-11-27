#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
chat_cli=${1:?chat fixture binary}
journal_reader=${2:?raw journal reader}
peer_start
printf 'KEEP_TOOL_RESULT\n' >"$work/keep.txt"
printf 'DROP_TOOL_RESULT\n' >"$work/drop.txt"
unicode_reply='KEEPRESPONSE '
for ((i=0; i<700; i++)); do unicode_reply+='€'; done
for chat in false true; do
  binary="$cli"; [[ "$chat" == false ]] || binary="$chat_cli"
  base[0]="$binary"
  plan "$(jq -nc --argjson chat "$chat" --arg reply "$unicode_reply" \
    '{chat:$chat,plan:[{tool:"read_file",arguments:{path:"keep.txt"}},$reply]}')"
  terminal_start -N
  prompt 'KEEP_PROMPT' 'KEEPRESPONSE'
  send '!printf KEEP_SHELL\r'; expect 'Shell command exited 0'
  plan "{\"chat\":$chat,\"plan\":[{\"pause\":true,\"tool\":\"read_file\",\"arguments\":{\"path\":\"drop.txt\"}},\"DROPRESPONSE\"]}"
  send 'DROP_PROMPT\r'; expect 'STREAM in flight'
  send '/trim 1\033\r'; expect 'Q 1. /trim 1'
  absent "$term/feed" '$ /trim 1'
  send '\033e'; expect_prompt '/trim 1'
  send '\025/trim 0\r'; expect 'Q 1. /trim 0'
  send 'DROP_STEERING\033\r'
  release; expect_assistant 'DROPRESPONSE'; expect 'Worked for'
  expect 'Trimmed 0 newest history entries'
  absent "$term/feed" 'require an idle runtime'
  send '/trim\r'; expect 'Each turn includes the user prompt and its response.'
  expect '1. DROPRESPONSE'; expect '2. Shell: printf KEEP_SHELL'; expect '3. KEEPRESPONSE'
  send '/trim 0\r'; expect 'Trimmed 0 newest history entries'
  send '/trim -1\r'; expect 'Usage: /trim'
  send '/trim 999999999999999999999999\r'; expect 'nonnegative integer'
  send '/trim 4\r'; expect 'exceeds retained history entries'
  send '/trim 1\r'; expect 'Trimmed 1 newest history entry'
  send '/trim\r'; expect '1. Shell: printf KEEP_SHELL'; expect '2. KEEPRESPONSE'
  send '/export\r'; expect '.jsonl'
  terminal_close
  journal=$(find "$root/data/cai/exports" -name '*.jsonl' -type f | sort | tail -1)
  contains "$journal" KEEP_PROMPT
  contains "$journal" KEEP_TOOL_RESULT
  contains "$journal" KEEP_SHELL
  absent "$journal" DROP_PROMPT
  absent "$journal" DROPRESPONSE
  absent "$journal" DROP_STEERING
  absent "$journal" DROP_TOOL_RESULT
  markdown=${journal%.jsonl}.md
  contains "$markdown" KEEPRESPONSE
  absent "$markdown" DROPRESPONSE
  original_id=$(basename "$journal" .jsonl)
  # Export already filters visibility. Inspect the native collection too:
  # removed context cannot survive inside older dependent commit records.
  "$journal_reader" --raw-journal "$work" "$original_id" "$root/raw.jsonl"
  contains "$root/raw.jsonl" KEEP_PROMPT
  contains "$root/raw.jsonl" KEEP_TOOL_RESULT
  contains "$root/raw.jsonl" KEEP_SHELL
  absent "$root/raw.jsonl" DROP_PROMPT
  absent "$root/raw.jsonl" DROPRESPONSE
  absent "$root/raw.jsonl" DROP_STEERING
  absent "$root/raw.jsonl" DROP_TOOL_RESULT
  jq -se '[.[]|select(.record_type=="commit")|.state] as $c |
    ($c|length)>1 and $c[-1].base_bytes>0 and $c[-1].history_append=="" and
    all(range(0; $c|length); $c[.].revision==.+1)' "$root/raw.jsonl" >/dev/null
  # Imported journals preserve exact turn/steering/shell ownership boundaries.
  run --import "$journal"; ok
  plan "{\"chat\":$chat,\"plan\":[\"AFTERTRIM\"]}"
  terminal_start
  absent "$term/text" DROPRESPONSE
  contains "$term/text" KEEPRESPONSE
  prompt 'NEXT_PROMPT' 'AFTERTRIM'
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  contains "$root/request" KEEP_PROMPT
  contains "$root/request" KEEP_TOOL_RESULT
  contains "$root/request" KEEP_SHELL
  absent "$root/request" DROP_PROMPT
  absent "$root/request" DROP_STEERING
  absent "$root/request" DROP_TOOL_RESULT
  send '/trim 2\r'; expect 'Trimmed 2 newest history entries'
  send '/trim\r'; expect '1. KEEPRESPONSE'
  terminal_close
  # The cut belongs solely to the active imported session.
  run --export "$original_id"; ok
  contains "$journal" KEEP_SHELL
done
