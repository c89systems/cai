#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
peer_start
export CAI_TEST_API_BASE_URL="$endpoint"
catalog='{"models":[{"slug":"gpt-6-luna","context_window":272000,"supported_reasoning_levels":[{"effort":"medium"},{"effort":"high"}]},{"slug":"account-catalog-marker","context_window":272000}]}'
config="$root/catalog.ini"
export CAI_TEST_CLIENT_CONFIG_TRACE="$root/client-config"
printf '[client]\ntimeout_ms = 20000\n' >"$config"
base+=(--config "$config")
catalog_plan() {
  rm -f "$root/peer/catalog_finished"
  plan "$(jq -n --argjson cat "$catalog" --argjson delay "$1" --argjson status "$2" '{catalog:$cat,catalog_delay_ms:$delay,catalog_status:$status,plan:[]}')"
}
compact_settings_summary() {
  awk '
    /^[[:space:]]*(## )?(Model|Reasoning)[[:space:]]*$/ {heading = 1}
    /^[[:space:]]*Current:/ {current = NR}
    /^[[:space:]]*Reasoning effort:/ {effort = NR}
    END {exit !(!heading && current && effort == current + 1)}
  ' "$term/feed"
}
# Assert the actual client configuration instead of delaying a response long
# enough to outlast the old hardcoded 1.5-second discovery deadline.
catalog_plan 0 200
# The input receipt must be visible while discovery is still blocked, before
# either catalog results or failure diagnostics. No inference or timed delay.
jq '.catalog_gate = "catalog-release"' "$root/peer/config.json" >"$root/peer/config.tmp"
mv "$root/peer/config.tmp" "$root/peer/config.json"
terminal_start -N --model gpt-6-luna
awk 'BEGIN {n=0} {if ($0 != 20000) exit 1; n++} END {if (n != 2) exit 1}' "$root/client-config"
send '/model account-catalog-m\tX'; expect_prompt '/model account-catalog-mX'
send '\025/reasoning h\tX'; expect_prompt '/reasoning hX'
send '\025'
if [[ -f "$root/peer/gets" ]]; then absent "$root/peer/gets" '/models'; fi
send '/model\r'; expect '$ /model'
absent "$term/feed" account-catalog-marker
[[ ! -e "$root/peer/catalog_finished" ]]
touch "$root/peer/catalog-release"
expect account-catalog-marker
compact_settings_summary
absent "$term/feed" 'Model catalog unavailable'
wait_for test -s "$root/peer/catalog_finished"
send '/model account-catalog-m\t'; expect_prompt '/model account-catalog-marker'
send '\025/m account-catalog-m\t'; expect_prompt '/m account-catalog-marker'
send '\025/reasoning h\tX'; expect_prompt '/reasoning hX'
send '\025/reasoning\r'; expect 'Reasoning efforts advertised for gpt-6-luna:'
compact_settings_summary
absent "$term/feed" 'Provider-advertised choices'
send '/reasoning h\t'; expect_prompt '/reasoning high'
send '\025/r h\t'; expect_prompt '/r high'
send '\r'; expect 'Reasoning effort changed to high.'
# An explicit refresh preserves prior data if the provider is unavailable.
catalog_plan 0 503
send '/model\r'; expect 'Using cached model catalog'
expect 'Model catalog unavailable'; expect 'http_status: 503'
absent "$term/feed" 'HTTP request failed'
contains "$term/feed" account-catalog-marker
send '/model account-catalog-m\t'; expect_prompt '/model account-catalog-marker'
send '\025'
original_catalog=$catalog
catalog='{"models":[{"slug":"gpt-6-luna","context_window":272000,"supported_reasoning_levels":[{"effort":"high"}]},{"slug":"account-replacement","context_window":272000,"supported_reasoning_levels":[{"effort":"low"}]}]}'
catalog_plan 0 200
send '/model\r'; expect account-replacement
wait_for test -s "$root/peer/catalog_finished"
send '/reasoning\r'; expect 'Reasoning efforts advertised for gpt-6-luna:'
send '/reasoning m\tX'; expect_prompt '/reasoning mX'
send '\025'
send '/model account-catalog-m\tX'; expect_prompt '/model account-catalog-mX'
send '\025/m account-rep\t'; expect_prompt '/m account-replacement'
send '\r'; expect 'Model changed to account-replacement.'
send '/r h\tX'; expect_prompt '/r hX'
send '\025/r\r'; expect 'Reasoning efforts advertised for account-replacement:'
send '/reasoning l\t'; expect_prompt '/reasoning low'
send '\r'; expect 'Reasoning effort changed to low.'
terminal_close
# A genuinely short configured deadline still applies, produces one notice,
# and can be retried immediately without waiting through the failure cooldown.
printf '[client]\ntimeout_ms = 100\n' >"$config"
# A fresh registry definition seeds the new deadline; disk edits do not
# overwrite the agent already used by the preceding scenario.
base+=(--namespace-prefix short-deadline)
catalog=$original_catalog
catalog_plan 350 200
terminal_start -N
send '/model\r'; expect 'Model list unavailable'; expect 'Timeout was reached'
absent "$term/feed" 'HTTP transport failed'
[[ $(grep -c 'Model catalog unavailable' "$term/feed") == 1 ]]
contains "$term/raw" $'\033[0;92m$\033[0m'
absent "$term/raw" $'\033[0;91m$\033[0m'
wait_for test -s "$root/peer/catalog_finished"
catalog_plan 0 200
send '/model\r'; expect account-catalog-marker
contains "$term/raw" $'\033[0;92m$\033[0m'
terminal_close
logs
contains "$root/logs.jsonl" cai.http.transport_error
contains "$root/logs.jsonl" cai.models.catalog
