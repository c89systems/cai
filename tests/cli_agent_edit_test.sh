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
test ! -e "$directory/CREDENTIALS.ini"
test ! -e "$directory/tools"
if grep -Eq 'edit-private-key|replacement-api-key|edit-refresh-token|edit-mcp-key|edit-oidc-id|edit-oidc-secret|edit-mcp-environment|^[[:space:]]*api_key[[:space:]]*=' "$1"; then
  exit 91
fi
grep -Fxq '# api_key = ""' "$1"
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
set_key() { sed -i "/^\[client\]/,/^\[/{s/^# api_key = \"\"$/api_key = \"$1\"/;}" "$2"; }
case "$CAI_TEST_EDIT_MODE" in
  save) printf 'EDITED_AGENT_INSTRUCTIONS\n' >"$2"; printf 'EDITED_GLOBAL_INSTRUCTIONS\n' >"$3" ;;
  whitespace) printf ' \n\t\n' >"$3" ;;
  replace) set_key replacement-api-key "$1" ;;
  clear) set_key '' "$1" ;;
  cancel) set_key cancelled-api-key "$1"; exit 1 ;;
  signal) kill -INT $$ ;;
  invalid) printf '[agent]\nunknown_field=true\n' >"$1" ;;
  duplicate) printf '\n[client]\napi_key="duplicate"\napi_key="other"\n' >>"$1" ;;
  bootstrap) printf '\n[storage]\nsessions_store="elsewhere"\n' >>"$1" ;;
  nul) printf '\000' >>"$1" ;;
  missing_config) rm "$1" ;;
  fifo_config) rm "$1"; mkfifo "$1" ;;
  symlink_config) rm "$1"; ln -s "$CAI_TEST_EXTERNAL" "$1" ;;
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
CAI_TEST_MCP_SECRET = edit-mcp-environment
[mcp.fixture]
enabled = true
endpoint = "${endpoint%/v1}/mcp/alpha"
api_key = edit-mcp-key
[mcp.environment]
enabled = false
api_key_env = CAI_TEST_MCP_SECRET
[mcp.oidc]
enabled = false
oidc_issuer = "https://example.invalid"
oauth2_client_id = edit-oidc-id
oauth2_client_secret = edit-oidc-secret
[mcp.chatgpt]
endpoint = "${endpoint%/v1}/mcp/chatgpt"
INI
mkdir -p "$root/engineer/files"
printf 'BUNDLED_UNCHANGED\n' >"$root/engineer/files/resource.txt"
token='e30.eyJleHAiOjQxMDI0NDQ4MDB9.fixture'
jq -n --arg token "$token" '{auth_mode:"chatgpt",tokens:{id_token:$token,access_token:$token,refresh_token:"edit-refresh-token",account_id:"edit-account"}}' >"$root/auth.json"
run --make "$root/engineer" --from-auth-json "$root/auth.json"; ok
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
run --include-credentials --dump-agent engineer; ok
mv "$work/engineer" "$root/before-failures"
for mode in duplicate bootstrap nul missing_config fifo_config symlink_config; do
  CAI_TEST_EDIT_MODE=$mode run --edit-agent engineer; bad
  case "$mode" in
    duplicate) diagnostic='duplicate scalar setting' ;;
    bootstrap) diagnostic='host/bootstrap settings' ;;
    nul) diagnostic='NUL byte in configuration' ;;
    fifo_config) diagnostic='agent resource must be a regular file' ;;
    missing_config|symlink_config) diagnostic='cannot open agent resource' ;;
  esac
  contains "$root/stderr" "$diagnostic"
  absent "$root/stdout" 'Updated agent'
  [[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]
done
CAI_TEST_EDIT_MODE=symlink run --edit-agent engineer; bad
contains "$root/external.md" EXTERNAL_MUST_SURVIVE
[[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]
run --include-credentials --dump-agent engineer; ok
cmp "$root/before-failures/config.ini" "$work/engineer/config.ini"
cmp "$root/before-failures/SYSTEM_PROMPT.md" "$work/engineer/SYSTEM_PROMPT.md"
cmp "$root/before-failures/AGENTS.md" "$work/engineer/AGENTS.md"
rm -rf "$work/engineer"
CAI_TEST_EDIT_MODE=whitespace run --edit-agent engineer; ok
run --include-credentials --dump-agent engineer; ok
contains "$work/engineer/config.ini" edit-private-key
absent "$work/engineer/config.ini" cancelled-api-key
[[ ! -e "$work/engineer/AUTH.json" ]]
contains "$work/engineer/SYSTEM_PROMPT.md" EDITED_AGENT_INSTRUCTIONS
contains "$work/engineer/files/resource.txt" BUNDLED_UNCHANGED
[[ ! -e "$work/engineer/AGENTS.md" ]]
rm -rf "$work/engineer"

CAI_TEST_EDIT_MODE=replace run --edit-agent engineer; ok
plan '{"plan":["EDITED_KEY_WORKED"]}'
run --use engineer -Nni second; ok
contains "$root/stdout" EDITED_KEY_WORKED
tail -1 "$root/peer/headers.jsonl" >"$root/replacement-headers"
contains "$root/replacement-headers" 'Bearer replacement-api-key'
CAI_TEST_EDIT_MODE=clear run --edit-agent engineer; ok
run --include-credentials --dump-agent engineer; ok
grep -Fxq 'api_key = ""' "$work/engineer/config.ini"
absent "$work/engineer/config.ini" replacement-api-key
absent "$work/engineer/config.ini" edit-private-key
[[ ! -e "$work/engineer/AUTH.json" ]]
rm -rf "$work/engineer"

export CAI_TEST_EDIT_CLI="$cli" CAI_TEST_EDIT_WORK="$work" CAI_TEST_EDIT_SOURCE="$root/engineer"
printf 'CONCURRENT_VALID_INSTRUCTIONS\n' >"$root/engineer/SYSTEM_PROMPT.md"
CAI_TEST_EDIT_MODE=conflict run --edit-agent engineer; bad
contains "$root/stderr" 'agent changed while editing'
[[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]
run --dump-agent engineer; ok
contains "$work/engineer/SYSTEM_PROMPT.md" CONCURRENT_VALID_INSTRUCTIONS
[[ $(requests) == 2 ]]
rm -rf "$work/engineer"

cat >"$root/credential-editor" <<'EDITOR'
#!/bin/sh
set -eu
test "$#" -eq 3
directory=${1%/*}
test "$(stat -c %a "$directory")" = 700
test "$(stat -c %a "$1")" = 600
test ! -e "$directory/CREDENTIALS.ini"
test ! -e "$directory/AUTH.json"
if grep -q edit-refresh-token "$1"; then exit 91; fi
case "$CAI_TEST_EDIT_MODE" in
  rotate)
    grep -Fxq 'api_key = "edit-private-key"' "$1"
    grep -Fxq 'api_key = "edit-mcp-key"' "$1"
    grep -Fxq 'CAI_TEST_MCP_SECRET = "edit-mcp-environment"' "$1"
    grep -Fxq 'oauth2_client_id = "edit-oidc-id"' "$1"
    grep -Fxq 'oauth2_client_secret = "edit-oidc-secret"' "$1"
    sed -i 's/edit-private-key/rotated-api-key/; s/edit-mcp-key/rotated-mcp-key/; s/edit-mcp-environment/rotated-mcp-environment/; s/edit-oidc-id/rotated-oidc-id/; s/edit-oidc-secret/rotated-oidc-secret/' "$1"
    cp "$1" "$directory/editor-backup"
    ;;
  cancel)
    sed -i 's/rotated-api-key/cancelled-api-key/' "$1"
    exit 1
    ;;
  invalid)
    sed -i 's/rotated-api-key/rejected-api-key/' "$1"
    printf '\n[client]\nunknown_credential_setting=true\n' >>"$1"
    ;;
  comment)
    grep -Fxq 'api_key = "rotated-api-key"' "$1"
    sed -i 's/^api_key = "rotated-api-key"$/  #api_key  =  "rotated-api-key" ; keep for later/' "$1"
    ;;
  commented)
    grep -Fxq '  #api_key  =  "rotated-api-key" ; keep for later' "$1"
    if grep -Eq '^[[:space:]]*api_key.*rotated-api-key' "$1"; then exit 92; fi
    grep -Fxq 'api_key = "rotated-mcp-key"' "$1"
    ;;
  masked)
    if grep -q rotated-api-key "$1"; then exit 92; fi
    sed -i '/^api_key_env = "CAI_TEST_MCP_SECRET"$/s/^/# /' "$1"
    printf '\n# Edit from the masked view.\n' >>"$1"
    ;;
  masked_remove) sed -i '/keep for later/d' "$1" ;;
  retire_env) sed -i '/^CAI_TEST_MCP_SECRET = /s/^/; /' "$1" ;;
  reactivate) sed -i 's/^  #api_key  =  "rotated-api-key" ; keep for later$/api_key = "rotated-api-key"/' "$1" ;;
  remove) sed -i '/rotated-api-key/d' "$1" ;;
  layout)
    grep -Fxq "$(printf '  api_key = "layout-private-key" ; supplied for this agent\r')" "$1"
    ;;
  *) exit 90 ;;
esac
EDITOR
chmod +x "$root/credential-editor"
EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=rotate run --edit-agent engineer --include-credentials; ok
for mode in cancel invalid; do
  EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=$mode run --edit-agent engineer --include-credentials; bad
  [[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]
done
run --include-credentials --dump-agent engineer; ok
contains "$work/engineer/config.ini" 'api_key = "rotated-api-key"'
contains "$work/engineer/config.ini" 'api_key = "rotated-mcp-key"'
contains "$work/engineer/config.ini" 'CAI_TEST_MCP_SECRET = "rotated-mcp-environment"'
contains "$work/engineer/config.ini" 'oauth2_client_id = "rotated-oidc-id"'
contains "$work/engineer/config.ini" 'oauth2_client_secret = "rotated-oidc-secret"'
[[ ! -e "$work/engineer/AUTH.json" ]]
[[ ! -e "$work/engineer/CREDENTIALS.ini" ]]
rm -rf "$work/engineer"
run --dump-agent engineer; ok
absent "$work/engineer/config.ini" rotated-api-key
absent "$work/engineer/config.ini" rotated-mcp-key
absent "$work/engineer/config.ini" rotated-mcp-environment
absent "$work/engineer/config.ini" rotated-oidc-id
absent "$work/engineer/config.ini" rotated-oidc-secret
[[ ! -e "$work/engineer/AUTH.json" ]]
rm -rf "$work/engineer"
plan '{"plan":["LOGIN_FLOW_CREDENTIAL_PRESERVED"]}'
run --use engineer --mcp -Nni 'use managed login after editing'; ok
contains "$root/stdout" LOGIN_FLOW_CREDENTIAL_PRESERVED
json "$root/peer/mcp_requests.jsonl" 'select(.authorization == "Bearer e30.eyJleHAiOjQxMDI0NDQ4MDB9.fixture")'
json "$root/peer/mcp_requests.jsonl" 'select(.authorization == "Bearer rotated-mcp-key")'

EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=comment run --edit-agent engineer --include-credentials; ok
EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=masked run --edit-agent engineer; ok
EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=masked_remove run --edit-agent engineer; bad
contains "$root/stderr" 'use --include-credentials to change or remove a masked credential line'
EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=commented run --edit-agent engineer --include-credentials; ok
run --dump-agent engineer; ok
absent "$work/engineer/config.ini" rotated-api-key
absent "$work/engineer/config.ini" rotated-mcp-environment
rm -rf "$work/engineer"
run --include-credentials --dump-agent engineer; ok
grep -Fxq '  #api_key  =  "rotated-api-key" ; keep for later' "$work/engineer/config.ini"
contains "$work/engineer/config.ini" '# Edit from the masked view.'
rm -rf "$work/engineer"
run --build "$root/copied" --use engineer; ok
contains "$root/copied/config.ini" 'name = "copied"'
absent "$root/copied/config.ini" rotated-mcp-environment
absent "$root/copied/config.ini" rotated-api-key
run --build "$root/private_copy" --use engineer --include-credentials; ok
grep -Fxq '  #api_key  =  "rotated-api-key" ; keep for later' "$root/private_copy/config.ini"
EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=retire_env run --edit-agent engineer --include-credentials; ok
run --dump-agent engineer; ok
absent "$work/engineer/config.ini" rotated-mcp-environment
rm -rf "$work/engineer"
run --dump-agent engineer --include-credentials; ok
grep -Fxq '; CAI_TEST_MCP_SECRET = "rotated-mcp-environment"' "$work/engineer/config.ini"
rm -rf "$work/engineer"
plan '{"plan":["COMMENTED_KEY_IS_INACTIVE"]}'
run --use engineer -Nni 'activate without the commented key'; ok
contains "$root/stdout" COMMENTED_KEY_IS_INACTIVE
tail -1 "$root/peer/headers.jsonl" >"$root/commented-headers"
absent "$root/commented-headers" rotated-api-key
EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=reactivate run --edit-agent engineer --include-credentials; ok
plan '{"plan":["EXPLICITLY_RESTORED_KEY_IS_ACTIVE"]}'
run --use engineer -Nni 'activate after restoring the key'; ok
contains "$root/stdout" EXPLICITLY_RESTORED_KEY_IS_ACTIVE
tail -1 "$root/peer/headers.jsonl" >"$root/restored-headers"
contains "$root/restored-headers" 'Bearer rotated-api-key'
EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=remove run --edit-agent engineer --include-credentials; ok
run --include-credentials --dump-agent engineer; ok
absent "$work/engineer/config.ini" rotated-api-key
rm -rf "$work/engineer"

# Reopening an edit preserves explicit defaults, comments and layout.
run --build "$root/layout"; ok
run --make "$root/layout"; ok
cat >"$root/layout-editor" <<'EDITOR'
#!/bin/sh
set -eu
case "$CAI_TEST_EDIT_MODE" in
  layout)
    grep -Fxq '# prompt_history_limit = 200' "$1"
    sed -i 's/^# prompt_history_limit = 200$/# Keep this limit explicit.\nprompt_history_limit  =  200/; /^# auth_json = ""$/d' "$1"
    printf '\n[mcp.named]\nenabled = false\n# Keep my MCP section.\n' >>"$1"
    printf '\r\n[client]\r\n  # api_key = "" ; supplied for this agent\r\n# My final comment' >>"$1"
    cp "$1" "$CAI_TEST_EDIT_EXPECTED"
    sed -i 's/^  # api_key = ""/  api_key = "layout-private-key"/' "$1"
    ;;
  reopen) cmp -s "$CAI_TEST_EDIT_EXPECTED" "$1" ;;
  invalid)
    sed -i '/^prompt_history_limit  =  200$/d' "$1"
    printf '\n[client]\nunknown_edit_setting=true\n' >>"$1"
    ;;
  *) exit 90 ;;
esac
EDITOR
chmod +x "$root/layout-editor"
export CAI_TEST_EDIT_EXPECTED="$root/expected-config"
EDITOR="$root/layout-editor" CAI_TEST_EDIT_MODE=layout run --edit-agent layout; ok
EDITOR="$root/layout-editor" CAI_TEST_EDIT_MODE=invalid run --edit-agent layout; bad
for pass in 1 2; do
  EDITOR="$root/layout-editor" CAI_TEST_EDIT_MODE=reopen run --edit-agent layout; ok
done
EDITOR="$root/credential-editor" CAI_TEST_EDIT_MODE=layout run --edit-agent layout --include-credentials; ok
EDITOR="$root/layout-editor" CAI_TEST_EDIT_MODE=reopen run --edit-agent layout; ok
run --include-credentials --dump-agent layout; ok
contains "$work/layout/config.ini" 'api_key = "layout-private-key"'
contains "$work/layout/config.ini" 'prompt_history_limit  =  200'
contains "$work/layout/config.ini" '# Keep my MCP section.'
[[ ! -e "$work/layout/config.editor.ini" ]]
[[ ! -e "$work/layout/config.patch" ]]
plan '{"plan":["LAYOUT_AGENT_WORKED"]}'
run --use layout -Nni 'activate edited layout'; ok
contains "$root/stdout" LAYOUT_AGENT_WORKED
tail -1 "$root/peer/headers.jsonl" >"$root/layout-headers"
contains "$root/layout-headers" 'Bearer layout-private-key'
[[ -z $(find "$root/cache/cai/agents/layout" -name 'config*.ini' -o -name config.patch) ]]
[[ -z $(find "$TMPDIR" -mindepth 1 -print -quit) ]]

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
