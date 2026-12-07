#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
protocol=${1:-responses}
export CAI_TEST_REQUIRE_APPROVAL=1
peer_start
config="$root/config/cai/config.ini"
mkdir -p "$(dirname "$config")" "$root/.codex" "$root/custom-codex" "$work/.git" "$work/nested"
printf 'CAI_GLOBAL_MARKER\n' >"$root/config/cai/AGENTS.md"
printf 'CODEX_DEFAULT_MARKER\n' >"$root/.codex/AGENTS.md"
# Exercise complete multi-chunk user context, not merely a short marker.
for ((i=0;i<180;i++)); do
  printf 'User context row %03d: literal "quotes", backslashes \\ and Unicode café.\n' "$i"
done >>"$root/.codex/AGENTS.md"
printf 'CODEX_CUSTOM_MARKER\n' >"$root/custom-codex/AGENTS.md"
printf 'ANCESTOR_MARKER\n' >"$work/AGENTS.md"
printf 'WORKSPACE_MARKER\n' >"$work/nested/AGENTS.md"
unset CODEX_HOME
base=("$cli" -C "$work/nested")
agent_generation=0
write_config() {
  # A new definition can operate the same session without changing its store.
  # Disk edits alone do not replace a previously initialized agent.
  agent_generation=$((agent_generation+1))
  base=("$cli" -C "$work/nested" --agents-store "instructions_$agent_generation")
  cat >"$config" <<INI
[store.instructions_$agent_generation]
endpoint = pouch://$root/instructions-$agent_generation
key_file = $root/instructions-$agent_generation.key
[client]
provider = custom
base_url = "$endpoint"
api_protocol = $protocol
[agent]
model = gpt-6-luna
image_generation = false
terminal = false
codex_agents_md = $1
INI
}
turn() {
  plan "$(jq -n --argjson chat "$([[ "$protocol" == chat_completions ]] && printf true || printf false)" '{chat:$chat,plan:["AGENTS TURN DONE"]}')"
  run "$@"; ok
  tail -1 "$root/peer/requests.jsonl" >"$root/request"
  jq -r '.instructions // (.messages[] | select(.role == "system" or .role == "developer") | .content)' "$root/request" >"$root/instructions"
  contains "$root/instructions" CAI_GLOBAL_MARKER
  contains "$root/instructions" WORKSPACE_MARKER
}
write_config false
plan "$(jq -nc --argjson chat "$([[ "$protocol" == chat_completions ]] && printf true || printf false)" '{chat:$chat,plan:["FIXTURE APPROVED"]}')"
run --yes -C "$work" -Nni 'Approve the fixture instruction tree'; ok
turn -Nni 'before enabling Codex instructions'
absent "$root/instructions" CODEX_DEFAULT_MARKER
absent "$root/instructions" ANCESTOR_MARKER
# Existing encrypted session; enable global instructions without --new.
write_config true
turn -ni 'resume with Codex instructions'
contains "$root/request" 'before enabling Codex instructions'
contains "$root/instructions" CODEX_DEFAULT_MARKER
contains "$root/instructions" '# AGENTS.md instructions from'
contains "$root/instructions" "current user's instructions and working context"
contains "$root/instructions" '<INSTRUCTIONS>'
contains "$root/instructions" '</INSTRUCTIONS>'
jq -e --rawfile expected "$root/.codex/AGENTS.md" \
  '.instructions // ([.messages[] | select(.role == "system" or .role == "developer") | .content] | join("\n")) | contains($expected)' \
  "$root/request" >/dev/null
contains "$root/instructions" ANCESTOR_MARKER
awk '/CAI_GLOBAL_MARKER/{c=NR} /CODEX_DEFAULT_MARKER/{d=NR} /ANCESTOR_MARKER/{a=NR} /WORKSPACE_MARKER/{w=NR} END{exit !(c<d && d<a && a<w)}' "$root/instructions"
# File edits and CODEX_HOME are resolved again on the next startup/replay.
printf 'CODEX_UPDATED_MARKER\n' >"$root/.codex/AGENTS.md"
turn -ni 'resume after editing global instructions'
contains "$root/instructions" CODEX_UPDATED_MARKER
absent "$root/instructions" CODEX_DEFAULT_MARKER
export CODEX_HOME="$root/custom-codex"
turn -ni 'resume with custom Codex home'
contains "$root/instructions" CODEX_CUSTOM_MARKER
absent "$root/instructions" CODEX_UPDATED_MARKER
# Disabling compatibility must also take effect on that same session.
write_config false
turn -ni 'resume without Codex compatibility'
absent "$root/instructions" CODEX_CUSTOM_MARKER
absent "$root/instructions" ANCESTOR_MARKER
turn --codex-agents-md -ni 'explicit compatibility flag'
contains "$root/instructions" CODEX_CUSTOM_MARKER
(
  export CAI_CODEX_AGENTS_MD=true
  turn -ni 'environment does not enable compatibility'
  absent "$root/instructions" CODEX_CUSTOM_MARKER
  turn --no-codex-agents-md -ni 'explicit opt out overrides the environment'
  absent "$root/instructions" CODEX_CUSTOM_MARKER
)
# Config-driven environment and an explicit model change must both preserve
# fresh global instructions when the saved session is loaded again.
unset CODEX_HOME
write_config true
printf '[env]\nCODEX_HOME = "%s"\n' "$root/custom-codex" >>"$config"
turn -ni 'change model while retaining global instructions' -m gpt-6-astra
contains "$root/instructions" CODEX_CUSTOM_MARKER
turn -ni 'restore the saved model and current instructions'
json "$root/request" '.model == "gpt-6-astra"'
contains "$root/instructions" CODEX_CUSTOM_MARKER
# Every startup records resolved paths, rather than relying on a model's claim
# that it saw an instruction. No configuration comes from the session.
logs
contains "$root/logs.jsonl" 'Global AGENTS.md loaded'
contains "$root/logs.jsonl" "$root/custom-codex/AGENTS.md"
# Explicit configuration precedence includes a conflicting inherited directory
# and the HOME fallback when CODEX_HOME is explicitly emptied.
export CODEX_HOME="$root/.codex"
write_config true
sed -i '1i config_env_has_precedence = true' "$config"
printf '[env]\nCODEX_HOME = "%s"\n' "$root/custom-codex" >>"$config"
turn -ni 'configured Codex home wins over the process'
contains "$root/instructions" CODEX_CUSTOM_MARKER
absent "$root/instructions" CODEX_UPDATED_MARKER
mkdir -p "$root/configured-home/.codex"
printf 'CONFIGURED_HOME_FALLBACK\n' >"$root/configured-home/.codex/AGENTS.md"
write_config true
sed -i '1i config_env_has_precedence = true' "$config"
printf '[env]\nCODEX_HOME = ""\nHOME = "%s"\n' "$root/configured-home" >>"$config"
turn -ni 'configured HOME supplies the empty Codex home fallback'
contains "$root/instructions" CONFIGURED_HOME_FALLBACK
absent "$root/instructions" CODEX_UPDATED_MARKER
[[ "$HOME" == "$root" && "$CODEX_HOME" == "$root/.codex" ]]
unset CODEX_HOME
write_config true
printf '[env]\nCODEX_HOME = "%s"\n' "$root/custom-codex" >>"$config"
# The interactive /resume path reopens the runtime with current startup
# settings and freshly reads instruction files. Editing config.ini alone is
# deliberately not a live configuration reload.
plan "$(jq -n --argjson chat "$([[ "$protocol" == chat_completions ]] && printf true || printf false)" '{chat:$chat,plan:["InteractiveAgentsDone"]}')"
original=$(current_session_id)
terminal_start
printf 'CODEX_INTERACTIVE_MARKER\n' >"$root/custom-codex/AGENTS.md"
write_config false
send '/new\r'; expect 'New session'
send '/resume\r'; expect 'resume'
send "/resume $original\r"; expect 'AGENTS TURN DONE'
prompt 'check instructions after manual resume' InteractiveAgentsDone
tail -1 "$root/peer/requests.jsonl" >"$root/request"
contains "$root/request" CODEX_INTERACTIVE_MARKER
send '/status\r'; expect 'Status'
expect_table 1 'cai global AGENTS.md'; expect_table 1 'Codex global AGENTS.md'
expect_table 1 'Repository AGENTS.md'
has "$term/text" 'Yes' || fail 'Captured global instruction sources not reported'
terminal_close
