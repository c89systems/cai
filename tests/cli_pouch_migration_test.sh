#!/usr/bin/env bash
# Run with the new cai executable and one built against liblockdc 0.31.x.
set -euo pipefail
if [[ $# != 2 ]]; then
  printf 'Usage: %s UPGRADED_CAI LEGACY_CAI\n' "$0" >&2
  exit 2
fi
legacy_cli=$(realpath "$2")
source "$(dirname "$0")/cli_test_common.sh"
export CAI_TERMINAL_PEER="${CAI_TERMINAL_PEER:-$(dirname "$cli")/cai_terminal_peer}"
peer_start
base[0]="$legacy_cli"
run --build "$root/legacy_agent"; ok
printf '\n[client]\napi_key="migration-fixture-key"\n' >>"$root/legacy_agent/config.ini"
printf 'LEGACY AGENT INSTRUCTIONS\n' >"$root/legacy_agent/SYSTEM_PROMPT.md"

# Exercise an agent-only store before adding any session collections.
agent_only="$root/agent-only"
run --state-dir "$agent_only" --make "$root/legacy_agent"; ok
run --state-dir "$agent_only" --dump-agent legacy_agent --include-credentials; ok
mv "$work/legacy_agent" "$root/agent-only-before"
[[ -d "$agent_only/pouch/.lease-guards" ]]
cp "$agent_only/pouch.key" "$root/agent-only.key"
base[0]="$cli"
run --state-dir "$agent_only" --dump-agent legacy_agent --include-credentials; ok
[[ -f "$agent_only/pouch" && ! -e "$agent_only/pouch.cai-locks" ]]
cmp "$root/agent-only.key" "$agent_only/pouch.key"
cmp "$root/agent-only-before/config.ini" "$work/legacy_agent/config.ini"
cmp "$root/agent-only-before/SYSTEM_PROMPT.md" "$work/legacy_agent/SYSTEM_PROMPT.md"
mv "$work/legacy_agent" "$root/agent-only-after"

# A live legacy writer must keep its lock directories and committed session.
base[0]="$legacy_cli"
run --make "$root/legacy_agent"; ok
plan '{"plan":["LEGACY SESSION ANSWER"]}'
terminal_start -N --use legacy_agent
prompt 'legacy session prompt' 'LEGACY SESSION ANSWER'
id=$(current_session_id)
[[ -n "$id" ]]
store="$root/state/cai/pouch"
key="$root/state/cai/pouch.key"
[[ -d "$store/.lease-guards" && -d "$store/.session-locks" ]]
cp "$key" "$root/original.key"
base[0]="$cli"
run --dump-agent legacy_agent; bad
contains "$root/stderr" 'close all legacy Pouch clients before upgrading'
[[ -d "$store/.lease-guards" && -d "$store/.session-locks" ]]
terminal_close

# A previous migration could have staged some locks beside the legacy root.
mkdir -m 700 "$store.cai-locks" "$store.cai-locks/.lease-guards"
touch "$store.cai-locks/.lease-guards/old-lock"

# Opting out leaves the same legacy store and guards available to 0.31.x.
run --lockd "pouch://$store?disable_migration=true" --dump-agent legacy_agent; bad
contains "$root/stderr" 'legacy pouch requires migration'
[[ -d "$store/.lease-guards" && -d "$store/.session-locks" ]]
[[ -f "$store.cai-locks/.lease-guards/old-lock" ]]
base[0]="$legacy_cli"
run --list-all; ok; cp "$root/stdout" "$root/list-before"
run --export "$id"; ok
export_dir="$root/data/cai/exports/$id"
cp "$export_dir/$id.jsonl" "$root/original.jsonl"
cp "$export_dir/$id.md" "$root/original.md"

# The same pathname and key must serve the same agent and session after import.
base[0]="$cli"
run --dump-agent legacy_agent --include-credentials; ok
[[ -f "$store" && ! -e "$store.cai-locks" ]]
cmp "$root/original.key" "$key"
cmp "$root/agent-only-before/config.ini" "$work/legacy_agent/config.ini"
run --list-all; ok; cmp "$root/stdout" "$root/list-before"
run --export "$id"; ok
cmp "$root/original.md" "$export_dir/$id.md"
normalize_export() {
  jq -sc 'map(if .record_type=="commit" then .commit_created_at_ns=0 else . end)' "$1"
}
normalize_export "$root/original.jsonl" >"$root/original-normalized.json"
normalize_export "$export_dir/$id.jsonl" >"$root/migrated-normalized.json"
cmp "$root/original-normalized.json" "$root/migrated-normalized.json"

plan '{"plan":["RESUMED AFTER MIGRATION"]}'
run --resume "$id" -ni 'continue the migrated session'; ok
contains "$root/stdout" 'RESUMED AFTER MIGRATION'
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" 'legacy session prompt'
contains "$root/request" 'LEGACY SESSION ANSWER'
contains "$root/request" 'LEGACY AGENT INSTRUCTIONS'
tail -1 "$root/peer/headers.jsonl" >"$root/headers"
contains "$root/headers" 'Bearer migration-fixture-key'
printf 'Agent-only and populated session stores migrated, and the session resumed.\n'
