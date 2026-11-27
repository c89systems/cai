#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start
width=40
for colors in yes no; do
  if [[ "$colors" == no ]]; then export NO_COLOR=1; else unset NO_COLOR; fi
  terminal_start -N
  if [[ "$colors" == yes ]]; then
    send '/help\r'; expect manual.
    sed -E $'s/\033\[[0-?]*[ -/]*[@-~]//g' "$term/feed" >"$root/help"
    for alias in /m /r /t; do grep -Eq "$alias([^a-zA-Z]|$)" "$root/help"; done
    for hint in Ctrl-Y Alt-Y Alt-K Alt-J Alt-N Ctrl-T Ctrl-G Ctrl-_ 'Bracketed' 'ten-entry' 'stash'; do contains "$root/help" "$hint"; done
    send 'YANK_DRAFT\025\031'; expect_prompt YANK_DRAFT
    send '\025'
    send '/t\r'; expect 'Current: default:default'; expect 'pairings'
  fi
  for command in '/m gpt-6-luna low' '/r medium' '/reasoning_summary concise' '/output full'; do
    offset=$(wc -c <"$term/raw")
    send "$command\r"; expect "\$ $command"
    case "$command" in
      /m*) expect 'Model changed' ;;
      /reasoning_summary*) expect 'Reasoning summary changed' ;;
      /r*) expect 'Reasoning effort changed' ;;
      /output*) expect 'setting applies' ;;
    esac
    tail -c +$((offset+1)) "$term/raw" >"$root/command"
    if [[ "$colors" == yes ]]; then
      contains "$root/command" $'\033[0;92m$\033[0m '
      grep -aEq $'\033\\[(0;)?1;34m/' "$root/command"
    else
      absent "$root/command" $'\033[0;92m$'
      absent "$root/command" $'\033[0;1m\033[34m'
    fi
    absent "$root/command" $'\033[3m'
  done
  # Informational replies use Markdown, including the code spans in usage
  # text. Both styled and NO_COLOR output must consume Markdown delimiters.
  offset=$(wc -c <"$term/raw")
  send '/output\r'; expect 'Tool output: full.'; expect '/output full.'
  tail -c +$((send_feed_offset+1)) "$term/feed" >"$root/info"
  absent "$root/info" '**full**'; absent "$root/info" '`/output compact`'
  tail -c +$((offset+1)) "$term/raw" >"$root/styled-info"
  if [[ "$colors" == yes ]]; then
    grep -Eq $'\033\\[[0-9;]*[1-9][0-9;]*m/output compact\033\\[0m' "$root/styled-info"
  else
    if grep -Eq $'\033\\[[0-9;]*[1-9][0-9;]*m/output compact\033\\[0m' "$root/styled-info"; then
      fail 'NO_COLOR usage unexpectedly has a styled code span'
    fi
  fi
  send '/goal\r'; expect 'No goal.'; expect '/goal new TEXT'
  tail -c +$((send_feed_offset+1)) "$term/feed" >"$root/info"
  absent "$root/info" '`/goal new TEXT`'; absent "$root/info" '**No goal.**'
  send '/shell_context invalid\r'; expect 'Usage: /shell_context [on|off]'
  tail -c +$((send_feed_offset+1)) "$term/feed" >"$root/info"
  absent "$root/info" '`/shell_context'
  for command in /shell_context /reasoning_summary /reasoning_tool /review_and_fix \
                 /theme_offset /subagent_theme_offset /review_theme_offset; do
    send "${command//_/-}\\r"; expect 'Unknown command'
  done
  for command in '/r invalid' '/reasoning_summary invalid' '/output invalid' '/resume 999' '/resume invalid' '/unknown' '/mm'; do
    offset=$(wc -c <"$term/raw")
    send "$command\r"; expect "\$ $command"; expect '* ERROR:'
    tail -c +$((offset+1)) "$term/raw" >"$root/command"
    if [[ "$colors" == yes ]]; then
      contains "$root/command" $'\033[0;92m$\033[0m '
      grep -aEq $'\033\\[(0;)?1;34m/' "$root/command"
      contains "$root/command" $'\033[91m*\033[0m'
    else
      absent "$root/command" $'\033[0;92m$'
    fi
    # The receipt reports submission, never a deferred outcome. Errors follow
    # it, and no result/diagnostic emits another copy of the input.
    tail -c +$((send_feed_offset+1)) "$term/feed" | without_dtg >"$root/receipt"
    awk -v command="\$ $command" '
      index($0, command) { count++; seen=1 }
      /\* ERROR:/ { if (!seen) exit 1 }
      END { if (count != 1) exit 1 }
    ' "$root/receipt"
  done
  send '/status\r'; expect 'Use /tools for the full inventory.'
  tail -c +$((send_feed_offset+1)) "$term/feed" | without_dtg >"$root/receipt"
  awk '/\$ \/status/ { count++; seen=1 } /## Status/ { if (!seen) exit 1 }
       END { if (count != 1) exit 1 }' "$root/receipt"
  # An invalid command containing Markdown punctuation remains literal, wraps,
  # and is echoed before its error rather than after the result.
  send '/unknown **literal** _path_ `code` [label](url)\r'
  expect '* ERROR:'
  contains "$term/feed" '**literal**'
  contains "$term/feed" '`code`'
  # Model identifiers are literal code, even when they contain Markdown.
  send '/model odd_`literal`**name**\r'; expect 'Model changed to odd_`literal`**name**'
  if [[ "$colors" == yes ]]; then
    plan '{"plan":["QUIT TEST DONE"]}'
    prompt 'finish a turn before quitting' 'QUIT TEST DONE'
  fi
  # Both exit aliases replace the gray status message before releasing the
  # editor, without adding a farewell to the session feed.
  count=$(requests)
  if [[ "$colors" == yes ]]; then command=/quit; else command=/exit; fi
  terminal_close "$command"
  [[ $(requests) == "$count" ]]
  # The peer publishes its sticky-row snapshot before appending the matching
  # text frame. A pending Worked-for redraw can therefore arrive after send's
  # offset. Check from the applied quit command, not the input write.
  tail -c +$((send_offset+1)) "$term/text" | without_dtg |
    awk -v marker="\$ $command" 'index($0, marker) { applied=1 } applied' >"$root/farewell"
  contains "$root/farewell" "\$ $command"
  contains "$root/farewell" '! Goodbye.'
  absent "$root/farewell" 'Worked for'
  tail -c +$((send_feed_offset+1)) "$term/feed" >"$root/farewell-feed"
  absent "$root/farewell-feed" 'Goodbye.'
  # A no-output command terminates its input line without reserving an empty
  # response row. Closing Softline must not add a transcript separator.
  [[ $(tail -c 2 "$root/farewell-feed" | od -An -tx1 | tr -d '[:space:]') == 740a ]]
done
