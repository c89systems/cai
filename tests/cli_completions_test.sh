#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start
attach_options=()
mkdir -p "$root/skills/completion-skill" "$work/folder space" "$work/.git"
mkdir -p "$work/cycle-a" "$work/cycle-c"
printf 'child\n' >"$work/cycle-a/child.txt"
printf 'child\n' >"$work/cycle-c/child.txt"
printf 'sibling\n' >"$work/cycle-b.txt"
printf '%s\n' '---' 'name: completion-skill' 'description: Completion fixture.' '---' 'Skill instructions.' >"$root/skills/completion-skill/SKILL.md"
printf 'file\n' >"$work/report-unique.txt"
printf 'child\n' >"$work/folder space/deep-file.txt"
printf 'hidden\n' >"$work/.hidden-file"
ln -s 'folder space' "$work/linked-folder"
if [[ ${1:-local} != local ]]; then
  completion_runtime=$(mktemp -d "$support/../build/cmp.XXXXXX")
  base+=(--runtime-dir "$completion_runtime")
  export LOG_LEVEL=info
  for ((skill=1; skill<256; ++skill)); do
    printf -v skill_name 'filler-%03d' "$skill"
    mkdir "$root/skills/$skill_name"
    printf '%s\n' '---' "name: $skill_name" 'description: Filler.' '---' 'Only loaded on demand.' >"$root/skills/$skill_name/SKILL.md"
  done
  completion_owner=
  completion_cleanup() {
    local result=$?
    if [[ -n "$completion_owner" ]]; then
      kill -TERM "$completion_owner" 2>/dev/null || true
      wait "$completion_owner" 2>/dev/null || true
    fi
    if [[ $result == 0 ]]; then rm -rf -- "$completion_runtime"; fi
    cleanup "$result"
  }
  trap completion_cleanup EXIT
  "${base[@]}" -x -N --workspace-name completion-owner --skills --skills-dir "$root/skills" >"$root/owner.out" 2>"$root/owner.log" & completion_owner=$!
  wait_for has "$root/owner.log" 'Workspace server ready'
  if [[ $1 == embed ]]; then
    base=("$(realpath "$2")" "$completion_runtime" "$work" "${base[@]:1}")
  else
    # Initial named discovery resolves outside the client's provisional cwd.
    # File completions must use the verified owner's directory throughout.
    attach_options=(-C "$root" -s completion-owner)
  fi
fi
terminal_start -N --skills --skills-dir "$root/skills" "${attach_options[@]}"
if [[ ${1:-local} != local ]]; then
  # Only the owner has the loaded catalog. A frontend scan now sees a decoy.
  mv "$root/skills" "$root/server-only-skills"
  mkdir -p "$root/skills/client-only-decoy"
  printf '%s\n' '---' 'name: client-only-decoy' 'description: Must not be discovered by the frontend.' '---' >"$root/skills/client-only-decoy/SKILL.md"
fi
# Complete real slash commands, retaining the slash required by dispatch.
send '/stat\t\r'; expect_table 1 'Session ID'
send '/ski\t\r'; expect 'completion-skill'
[[ $(requests) == 0 ]]
# Both tokens match registered candidates. The shell shortcut must receive
# the literal @ and let the shell expand the variable.
send "!completion=EXPANDED; printf '%s %s\\\\n' @report-unique.txt \$completion-skill\r"
expect '@report-unique.txt EXPANDED-skill'
[[ $(requests) == 0 ]]
# Theme phrases use the same slash activation for both command names. Tab
# accepts a candidate without submitting it or changing the active theme.
send '/theme gru\t'; expect_prompt '/theme gruvbox'
[[ $(requests) == 0 ]]
send '\r'; expect 'Theme changed to gruvbox:gruvbox.'
send '/t :ayu-m\t'; expect_prompt '/t :ayu-mirage'
send '\r'; expect 'Theme changed to gruvbox:ayu-mirage.'
send '/theme riced:rose-pine-d\t'; expect_prompt '/theme riced:rose-pine-dawn'
send '\r'; expect 'Theme changed to riced:rose-pine-dawn.'
send '/t default:'; expect_prompt '/t default:'
send '\t'; expect_prompt '/t default:'
send '\r'; expect 'Theme changed to default:rose-pine-dawn.'
send '/theme :asc\t'; expect_prompt '/theme :ascii'
send '\r'; expect 'Theme changed to default:ascii.'
# A single alias remains first; subsequent Tab cycles its pair variants.
send '/t gru\t'; expect_prompt '/t gruvbox'
send '\t'; expect_prompt '/t gruvbox:'
send '\t'; expect_prompt '/t gruvbox:ascii'
send '\025'
# An unknown prefix is left untouched, and an unaccepted ghost is not sent.
send '/t no-such-theme\t'; expect_prompt '/t no-such-theme'
send '\025'
send '/theme :ayu-m\r'; expect 'unknown libmdf theme'
send '/t def\t\r'; expect 'Theme changed to default:default.'
[[ $(requests) == 0 ]]
last_input() {
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  jq -er '[.input[]? | select(.role=="user") | .content[]? | .text?] | last' "$root/request"
}
plan '{"plan":["FILE COMPLETED"]}'
prompt 'inspect @report-\t' 'FILE COMPLETED'
[[ $(last_input) == 'inspect report-unique.txt' ]]
# Spaces remain part of a matching path. Commit previews the directory's
# children, and the native editor removes the leading @ on submission.
plan '{"plan":["DIRECTORY COMPLETED"]}'
prompt 'inspect @fold\t\033[C\t' 'DIRECTORY COMPLETED'
[[ $(last_input) == 'inspect folder space/deep-file.txt' ]]
# Repeated Tab stays within the sibling list, including a unique directory.
# Neither a directory match nor a cycle wrap may silently enter its children.
cycle_prompt() { sed -n 's/^> //p' "$term/prompt"; }
cycle_sibling() {
  case $(cycle_prompt) in
    'inspect @cycle-a/'|'inspect @cycle-b.txt'|'inspect @cycle-c/') return 0 ;;
    *) return 1 ;;
  esac
}
cycle_next() { cycle_sibling && [[ $(cycle_prompt) != "$cycle_previous" ]]; }
send 'inspect @cycle-\t'; wait_for cycle_sibling
cycle_first=$(cycle_prompt)
cycle_previous=$cycle_first
cycle_siblings=("$cycle_first")
for ((candidate=0; candidate<3; ++candidate)); do
  send '\t'; wait_for cycle_next
  cycle_previous=$(cycle_prompt)
  if ((candidate<2)); then cycle_siblings+=("$cycle_previous"); fi
done
[[ "$cycle_previous" == "$cycle_first" ]]
[[ $(printf '%s\n' "${cycle_siblings[@]}" | sort -u | wc -l) == 3 ]]
plan '{"plan":["SIBLINGS CYCLED"]}'
send '\r'; expect 'SIBLINGS CYCLED'; expect 'Worked for'
[[ $(last_input) == "${cycle_first/@/}" ]]
send 'inspect @fold\t\t'; expect_prompt 'inspect @folder space/'
send '\025'
# Both native commit keys accept/commit directories and preserve completed
# leaves across no-op forward keys. Enter never submits a child ghost.
plan '{"plan":["CTRL-F COMMITTED"]}'
prompt 'inspect @fold\t\006\t\006\006' 'CTRL-F COMMITTED'
[[ $(last_input) == 'inspect folder space/deep-file.txt' ]]
plan '{"plan":["CHILD GHOST NOT SUBMITTED"]}'
prompt 'inspect @fold\033[C' 'CHILD GHOST NOT SUBMITTED'
[[ $(last_input) == 'inspect folder space/' ]]
plan '{"plan":["SKILL COMPLETED"]}'
prompt 'Use $comple\t' 'SKILL COMPLETED'
[[ $(last_input) == 'Use completion-skill' ]]
if [[ ${1:-local} != local ]]; then
  plan '{"plan":["OWNER CATALOG CHECKED"]}'
  prompt 'Use $client-\t' 'OWNER CATALOG CHECKED'
  [[ $(last_input) == 'Use $client-' ]]
fi
plan '{"plan":["HIDDEN COMPLETED"]}'
prompt 'inspect @.hid\t' 'HIDDEN COMPLETED'
[[ $(last_input) == 'inspect .hidden-file' ]]
# Directory symlinks are names, not recursive traversal requests.
plan '{"plan":["SYMLINK COMPLETED"]}'
prompt 'inspect @linked-\t' 'SYMLINK COMPLETED'
[[ $(last_input) == 'inspect linked-folder' ]]
# Enter submits actual text, never an unaccepted completion ghost.
plan '{"plan":["NO GHOST SUBMITTED"]}'
prompt 'inspect @report-' 'NO GHOST SUBMITTED'
[[ $(last_input) == 'inspect @report-' ]]
plan '{"plan":["LITERAL TEXT KEPT"]}'
prompt 'email example@host.test costs$10' 'LITERAL TEXT KEPT'
[[ $(last_input) == 'email example@host.test costs$10' ]]
# A new activation refreshes the directory; it does not reuse a stale scan.
printf 'fresh\n' >"$work/fresh-after-start.txt"
plan '{"plan":["FRESH COMPLETED"]}'
prompt 'inspect @fresh-\t' 'FRESH COMPLETED'
[[ $(last_input) == 'inspect fresh-after-start.txt' ]]
# Catalog completion remains available during a live provider response.
plan '{"plan":[{"pause":true,"text":"STREAM COMPLETED"}]}'
send 'hold a response\r'; expect 'STREAM in flight'
send '/t :ayu-m\t'; expect_prompt '/t :ayu-mirage'
send '\025'
send 'Use $comple\t'; expect_prompt 'Use $completion-skill'
send '\025'
release; expect 'STREAM COMPLETED'; expect 'Worked for'
terminal_close
