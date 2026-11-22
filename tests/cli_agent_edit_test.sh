#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start
export TMPDIR="$root/private-tmp"
mkdir -p "$TMPDIR"
export CAI_TEST_EDIT_LOG="$root/edit-path" CAI_TEST_EDIT_MODE=save
export EDITOR="$root/editor.sh --fixture"
unset VISUAL
cat >"$root/editor.sh" <<'EDITOR'
#!/bin/sh
set -eu
test "$1" = --fixture
shift
test "$#" = 3
directory=${1%/*}
printf '%s\n' "$directory" >"$CAI_TEST_EDIT_LOG"
test "$1" = "$directory/config.ini"
test "$2" = "$directory/SYSTEM_PROMPT.md"
test "$3" = "$directory/AGENTS.md"
test "$(stat -c %a "$directory")" = 700
test "$(stat -c %a "$1")" = 600
test ! -e "$directory/AUTH.json"
test ! -e "$directory/tools"
grep -q edit-private-key "$1"
test "$(grep -Fxc '[agent]' "$1")" = 1
test "$(grep -Fxc '[client]' "$1")" = 1
test "$(grep -Fxc '[env]' "$1")" = 1
test "$(grep -Fxc '[mcp.fixture]' "$1")" = 1
grep -Fxq '# auth_json = ""' "$1"
grep -Fxq '# prompt_history_limit = 200' "$1"
grep -Fxq 'codex_agents_md = "true"' "$1"
grep -Fxq 'reasoning_tool = "true"' "$1"
grep -Fxq 'CAI_TEST_AGENT_ENV = "literal"' "$1"
grep -Fxq 'enabled = "false"' "$1"
printf 'editor backup\n' >"$directory/config.ini.bak"
mkdir -p "$directory/backups/nested"
printf 'editor recovery\n' >"$directory/backups/nested/config.ini"
case "$CAI_TEST_EDIT_MODE" in
  save) printf 'EDITED_AGENT_INSTRUCTIONS\n' >"$2"; printf 'EDITED_GLOBAL_INSTRUCTIONS\n' >"$3" ;;
  whitespace) printf ' \n\t\n' >"$3" ;;
  cancel) exit 1 ;;
  signal) kill -INT $$ ;;
  invalid) printf '[agent]\nunknown_field=true\n' >"$1" ;;
  rename) sed -i 's/name = "engineer"/name = "different"/' "$1" ;;
  symlink) rm "$2"; ln -s "$CAI_TEST_EXTERNAL" "$2" ;;
  conflict) "$CAI_TEST_EDIT_CLI" --no-config -C "$CAI_TEST_EDIT_WORK" --yes --make "$CAI_TEST_EDIT_SOURCE" ;;
  *) exit 90 ;;
esac
EDITOR
chmod +x "$root/editor.sh"
run --build "$root/engineer"; ok
cat >>"$root/engineer/config.ini" <<INI
[client]
api_key = edit-private-key
[agent]
codex_agents_md = true
[agent]
reasoning_tool = true
[env]
CAI_TEST_AGENT_ENV = literal
[mcp.fixture]
enabled = false
endpoint = "http://127.0.0.1:1/disabled"
INI
mkdir -p "$root/engineer/files"
printf 'BUNDLED_UNCHANGED\n' >"$root/engineer/files/resource.txt"
run --make "$root/engineer"; ok
run --edit-agent engineer; ok
contains "$root/stdout" 'Updated agent engineer.'
[[ ! -e $(cat "$CAI_TEST_EDIT_LOG") ]]
[[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]
plan '{"plan":["EDITED_AGENT_WORKED"]}'
run --use engineer -Nni first; ok
contains "$root/peer/requests.jsonl" EDITED_AGENT_INSTRUCTIONS
contains "$root/peer/requests.jsonl" EDITED_GLOBAL_INSTRUCTIONS
contains "$root/peer/headers.jsonl" 'Bearer edit-private-key'

for mode in cancel signal invalid rename; do
  CAI_TEST_EDIT_MODE=$mode run --edit-agent engineer; bad
  [[ ! -e $(cat "$CAI_TEST_EDIT_LOG") ]]
  [[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]
done
printf 'EXTERNAL_MUST_SURVIVE\n' >"$root/external.md"
export CAI_TEST_EXTERNAL="$root/external.md"
CAI_TEST_EDIT_MODE=symlink run --edit-agent engineer; bad
contains "$root/external.md" EXTERNAL_MUST_SURVIVE
[[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]
CAI_TEST_EDIT_MODE=whitespace run --edit-agent engineer; ok
run --include-credentials --dump-agent engineer; ok
contains "$work/engineer/config.ini" edit-private-key
contains "$work/engineer/SYSTEM_PROMPT.md" EDITED_AGENT_INSTRUCTIONS
contains "$work/engineer/files/resource.txt" BUNDLED_UNCHANGED
[[ ! -e "$work/engineer/AGENTS.md" ]]
rm -rf "$work/engineer"

export CAI_TEST_EDIT_CLI="$cli" CAI_TEST_EDIT_WORK="$work" CAI_TEST_EDIT_SOURCE="$root/engineer"
printf 'CONCURRENT_VALID_INSTRUCTIONS\n' >"$root/engineer/SYSTEM_PROMPT.md"
CAI_TEST_EDIT_MODE=conflict run --edit-agent engineer; bad
contains "$root/stderr" 'agent changed while editing'
[[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]
run --dump-agent engineer; ok
contains "$work/engineer/SYSTEM_PROMPT.md" CONCURRENT_VALID_INSTRUCTIONS
[[ $(requests) == 1 ]]

# Vim's ordinary argument list refuses :q while files remain unopened.
# Open the full edit in tabs without changing the configured editor arguments.
run --build "$root/default"; ok
run --make "$root/default"; ok
mkdir "$root/editors"
cat >"$root/editors/vim" <<'EDITOR'
#!/bin/sh
set -eu
test "$1" = -p
shift
if [ "${0##*/}" = nvim ]; then
  test "$1" = -u && test "$2" = NONE
  shift 2
fi
test "$#" = 3
directory=${1%/*}
test "$1" = "$directory/config.ini"
test "$2" = "$directory/SYSTEM_PROMPT.md"
test "$3" = "$directory/AGENTS.md"
printf 'VISITED ALL EDITOR TABS\n' >"$2"
EDITOR
chmod +x "$root/editors/vim"
ln -s vim "$root/editors/vi"
ln -s vim "$root/editors/nvim"
export PATH="$root/editors:$PATH"
unset EDITOR
run --edit-agent default; ok
VISUAL='nvim -u NONE' run --edit-agent default; ok
run --dump-agent default; ok
contains "$work/default/SYSTEM_PROMPT.md" 'VISITED ALL EDITOR TABS'
[[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]

# A plain vi can be installed independently of Vim and has no tab option.
rm "$root/editors/vi"
printf '#!/bin/sh\ntest "$#" = 3 && test -f "$1"\n' >"$root/editors/vi"
chmod +x "$root/editors/vi"
run --edit-agent default; ok
