#!/usr/bin/env bash
cli_fixture_parent=$(dirname "$(dirname "$(realpath "$1")")")
source "$(dirname "$0")/cli_test_common.sh"
peer_start
plan '{"plan":["What should the agent accomplish?"]}'
run --builder -Nn; ok
contains "$root/stdout" 'What should the agent accomplish?'
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" 'helping the user build a complete stored agent'
contains "$root/request" 'Use only the tools present in this request and follow their schemas.'
contains "$root/request" 'Ask what it should accomplish'
absent "$root/request" '{{agent_identity}}'
plan '{"plan":["BUILDER_EXPLICIT_REQUEST"]}'
run --builder -Nni 'Create a source package for a documentation editor'; ok
contains "$root/stdout" BUILDER_EXPLICIT_REQUEST
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" 'Create a source package for a documentation editor'
absent "$root/request" 'Help me build an agent. Ask what it should accomplish'
printf 'EXPLICIT_PARENT_OVERRIDE\n' >"$root/override.md"
plan '{"plan":["PARENT_OVERRIDE_WORKED"]}'
run --builder -z "$root/override.md" -Nni 'use the supplied instructions'; ok
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" EXPLICIT_PARENT_OVERRIDE
absent "$root/request" 'helping the user build a complete stored agent'
before=$(requests)
run --builder --review -ni 'must not start'; bad
[[ $(requests) == "$before" ]]

# The live builder requires model credentials. Failed owner startup must
# replace the provisional connection status with a durable cause.
mkdir -p "$root/no-auth"
base=("$cli" --no-config --no-mcp -C "$root/no-auth" --state-dir "$root/no-auth/state"
      --runtime-dir "$root/no-auth/run")
terminal_launch --builder -N
wait_for test -s "$term/status"
wait "$terminal_pid" || :
terminal_pid=
[[ $(cat "$term/status") == 1 ]]
has "$term/feed" 'Workspace startup failed. selected agent has no native credentials'
has "$term/feed" '[paths] auth_json'
[[ -f "$term/message" ]]
absent "$term/message" 'Connecting to workspace server'
[[ $(requests) == "$before" ]]
