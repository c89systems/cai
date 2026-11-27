#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start
message='literal **stars** _path_ `tick` [name](url) café λ &amp;'
for n in {1..20}; do message+=" word_$n"; done
message+=' END_LITERAL'
export CAI_TEST_NOTICE_MESSAGE="$message"
printf '[env]\nNO_COLOR=1\n' >"$root/no-color.ini"
for width in 40 72; do
  if [[ "$width" == 72 ]]; then
    terminal_start -N --state-dir "$root/no-color-state" --config "$root/no-color.ini"
  else
    terminal_start -N
  fi
  expect END_LITERAL
  contains "$term/text" '* literal'
  for literal in '**stars**' _path_ '`tick`' '[name](url)' 'café λ' '&amp;'; do contains "$term/text" "$literal"; done
  grep -Eq '^  word_' "$term/text"
  if [[ "$width" == 40 ]]; then
    contains "$term/raw" $'\033[93m*\033[0m'
  else
    absent "$term/raw" $'\033[93m*\033[0m'
    send '/theme synthwave\r'; expect 'NO_COLOR keeps the prompt plain'
    send '/theme\r'; expect 'NO_COLOR is set'
    plan '{"plan":["**COLORLESS ANSWER**"]}'
    prompt 'instance color check' 'COLORLESS ANSWER'
    contains "$term/feed" '> instance color check'
    absent "$term/raw" $'\033[38;5;141m>'
    absent "$term/raw" $'\033[0;92m$'
    if grep -aEq $'\033\\[[0-9;]*[1-9][0-9;]*mCOLORLESS' "$term/raw"; then
      fail 'Instance NO_COLOR leaked Markdown styling'
    fi
  fi
  send '/goal\r'; expect 'No goal.'; expect 'manage one.'
  terminal_close
done
