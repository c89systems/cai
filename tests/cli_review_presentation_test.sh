#!/usr/bin/env bash
source "$(dirname "$0")/cli_test_common.sh"
protocol=${1:-responses}
scope=${2:-lifecycle}
# libmdf chooses the advertised 256-color palette; Softline uses RGB. Keep
# those independent so a sticky-line redraw cannot masquerade as a theme.
unset COLORTERM
peer_start
printf '[client]\napi_protocol=%s\n' "$protocol" >"$root/protocol.ini"
base+=(--config "$root/protocol.ini")
chat=false; [[ "$protocol" != chat_completions ]] || chat=true
report=$(jq -c . "$support/fixtures/review.json")
ready() { [[ $(requests) == "$expected_requests" ]]; }
palette() {
  local label=$1 expected_offset=${2:-0} offset
  offset=$(wc -c <"$term/raw")
  send '/theme_offset\r'; expect "Parent theme offset: $expected_offset."
  { tail -c +$((offset+1)) "$term/raw" | LC_ALL=C grep -oE '38;5;[0-9]+' || :; } |
    LC_ALL=C sort -u >"$root/$label.palette"
}
span_palette() {
  local label=$1 offset=$2 text=$3
  tail -c +$((offset+1)) "$term/raw" |
    LC_ALL=C grep -aoE $'\033\\[[0-9;]*38;5;[0-9]+m'"$text" |
    LC_ALL=C grep -oE '38;5;[0-9]+' |
    LC_ALL=C sort -u >"$root/$label.palette"
  [[ -s "$root/$label.palette" ]]
}
review_plan() {
  plan "$(jq -nc --argjson chat "$chat" --arg report "$report" '{chat:$chat,plan:[{pause:true,pause_text:"",text:$report}]}')"
}
if [[ "$scope" == plain ]]; then
  for mode in ascii no_color same_theme; do
    extra=()
    case "$mode" in
      no_color) export NO_COLOR=1; theme=dracula ;;
      same_theme) theme=dracula; extra=(--review-theme-offset 0) ;;
      *) theme=plain ;;
    esac
    review_plan
    terminal_start -N -t "$theme" "${extra[@]}"
    expected_requests=$(( $(requests)+1 ))
    send '/review custom Inspect the fixture\r'
    expect 'Review started'; wait_for ready
    release; expect 'Review finished'
    contains "$term/text" $'  Review started\n'
    contains "$term/text" $'  Review finished\n'
    if [[ "$mode" != same_theme ]]; then absent "$term/raw" '38;'; fi
    terminal_close
    unset NO_COLOR
  done
  exit 0
fi
export CAI_TEST_STEER_WORKER=1
printf 'REVIEW PALETTE FILE\n' >"$work/review.txt"
terminal_start -N -t dracula
send '/review_theme_offset\r'; expect 'Review theme offset: 1.'
send '/subagent_theme_offset\r'; expect 'Subagent theme offset: 0.'
palette parent
[[ -s "$root/parent.palette" ]]
plan "$(jq -nc --argjson chat "$chat" --arg report "$report" '{chat:$chat,plan:[
 {tool:"run_review",arguments:{target:"custom",instructions:"Inspect the fixture"}},
 {tool:"read_file",arguments:{path:"review.txt"}},
 {pause:true,pause_text:"",text:$report},"**REVIEW TOOL DONE** with `parent code`."]}')"
expected_requests=$(( $(requests)+3 ))
send 'review once\r'; expect '* Starting run_review'; expect 'Review started'; wait_for ready
absent "$term/text" '* Completed run_review'
# Softline can redraw between receipt writes and replay the current SGR.
# Assert the style attached to each visible span, independent of write chunks.
grep -Eq $'\033\\[(0;)?90m\\*' "$term/raw"
grep -Eq $'\033\\[(0;)?38;5;141mStarting' "$term/raw"
grep -Eq $'\033\\[(0;)?1;38;5;219mrun_review' "$term/raw"
grep -Eq $'\033\\[(0;)?38;5;108mRead' "$term/raw"
grep -Eq $'\033\\[(0;)?1;38;5;143mreview.txt' "$term/raw"
review_offset=$(wc -c <"$term/raw")
release; expect 'REVIEW TOOL DONE'; expect 'Worked for'
span_palette reviewer "$review_offset" handoff
grep -Eq $'\033\\[(0;)?38;5;141mCompleted' "$term/raw"
palette restored
cmp "$root/parent.palette" "$root/restored.palette"
start=$(without_dtg "$term/text" | grep -nF '* Starting run_review' | sed -n '1p' | cut -d: -f1)
handoff=$(without_dtg "$term/text" | grep -nF 'Review handoff' | sed -n '1p' | cut -d: -f1)
end=$(without_dtg "$term/text" | grep -nF '* Completed run_review' | sed -n '1p' | cut -d: -f1)
finished=$(without_dtg "$term/text" | grep -nF '  Review finished' | sed -n '1p' | cut -d: -f1)
[[ "$start" -lt "$handoff" && "$handoff" -lt "$finished" && "$finished" -lt "$end" ]]
# Failed preparation still has a start receipt, and never changes the palette.
plan "$(jq -nc --argjson chat "$chat" '{chat:$chat,plan:[
 {tool:"run_review",arguments:{target:"base",base:"missing-review-base"}},"FAILED PREPARATION DONE"]}')"
prompt 'review invalid base' 'FAILED PREPARATION DONE'
contains "$term/text" '* Failed run_review'
palette failed
cmp "$root/parent.palette" "$root/failed.palette"
# Manual review uses the same styling, including cancellation recovery.
for outcome in complete cancel; do
  review_plan
  expected_requests=$(( $(requests)+1 ))
  send '/review custom Inspect the fixture\r'
  expect 'Review started'; wait_for ready
  review_offset=$(wc -c <"$term/raw")
  if [[ "$outcome" == cancel ]]; then
    send '\033'; expect 'Review stopped.'
  fi
  release; expect 'Review finished'
  if [[ "$outcome" == complete ]]; then
    span_palette manual "$review_offset" handoff
    cmp "$root/reviewer.palette" "$root/manual.palette"
  fi
  palette after_manual
  cmp "$root/parent.palette" "$root/after_manual.palette"
done
# Ordinary children inherit the parent; an explicit offset changes only MDF.
for offset in 0 1234; do
  send "/subagent_theme_offset $offset\r"; expect "Subagent theme offset: $offset."
  plan "$(jq -nc --argjson chat "$chat" '{chat:$chat,plan:[
    {tool:"run_worker",arguments:{instructions:"Inspect the fixture"}},
    {pause:true,pause_text:"",text:"**WORKER-PROBE**"},"**PARENT-PROBE** WORKER DONE"]}')"
  expected_requests=$(( $(requests)+2 ))
  send 'delegate once\r'; expect '* Starting run_worker'; wait_for ready
  worker_offset=$(wc -c <"$term/raw")
  release; expect 'WORKER DONE'; expect 'Worked for'
  span_palette worker "$worker_offset" WORKER-PROBE
  span_palette worker_parent "$worker_offset" PARENT-PROBE
  if [[ "$offset" == 0 ]]; then cmp "$root/worker_parent.palette" "$root/worker.palette";
  elif cmp -s "$root/worker_parent.palette" "$root/worker.palette"; then fail 'child offset had no effect'; fi
done
send '/theme_offset 2\r'; expect 'Parent theme offset: 2.'
plan "$(jq -nc --argjson chat "$chat" '{chat:$chat,plan:["# Review handoff"]}')"
review_offset=$(wc -c <"$term/raw")
prompt 'Render a parent heading' 'Review handoff'
span_palette parent_two "$review_offset" handoff
send '/theme_offset 1\r'; expect 'Parent theme offset: 1.'
palette parent_one 1
review_plan
expected_requests=$(( $(requests)+1 ))
send '/review custom Check relative offsets\r'; expect 'Review started'; wait_for ready
review_offset=$(wc -c <"$term/raw")
release; expect 'Review finished'
span_palette nested "$review_offset" handoff
cmp "$root/parent_two.palette" "$root/nested.palette"
palette after_nested 1
cmp "$root/parent_one.palette" "$root/after_nested.palette"
send '/theme_offset 0\r'; expect 'Parent theme offset: 0.'
for setting in theme_offset subagent_theme_offset review_theme_offset; do
  send "/$setting -300\r"; expect 'theme offset: -300.'
  send "/$setting 9223372036854775808\r"; expect 'signed 64-bit integer'
  send "/$setting\r"; expect 'theme offset: -300.'
  send "/$setting 0\r"; expect 'theme offset: 0.'
done
id=$(current_session_id)
[[ $(grep -c '^  Review started$' "$term/feed") == 4 ]]
[[ $(grep -c '^  Review finished$' "$term/feed") == 4 ]]
before=$(requests)
send '/review base missing-review-base\r'
expect 'Review started'; expect 'Review finished'
expect 'failed to resolve the review merge base'
palette manual_preparation_failed
cmp "$root/parent.palette" "$root/manual_preparation_failed.palette"
[[ $(requests) == "$before" ]]
expected_boundaries=$(grep -c '^  Review started$' "$term/feed")
[[ $expected_boundaries == 5 && $(grep -c '^  Review finished$' "$term/feed") == "$expected_boundaries" ]]
terminal_close
before=$(requests)
terminal_start --resume "$id" -t dracula --replay-turns -1
expect 'Session resumed.'
contains "$term/text" 'Review subagent'
grep -Eq $'\033\\[(0;)?38;5;108mRead' "$term/raw"
grep -Eq $'\033\\[(0;)?1;38;5;143mreview.txt' "$term/raw"
# Socket replay is asynchronous and includes the operator documents from the
# failed manual preparation too. Match actual live boundaries, after they
# have arrived, rather than racing the welcome row or dropping that attempt.
replayed_boundaries() {
  [[ $(grep -c '^  Review started$' "$term/feed") == "$expected_boundaries" &&
     $(grep -c '^  Review finished$' "$term/feed") == "$expected_boundaries" ]]
}
wait_for replayed_boundaries
LC_ALL=C grep -oE '38;5;[0-9]+' "$term/raw" | LC_ALL=C sort -u >"$root/replay.palette"
while IFS= read -r color; do contains "$root/replay.palette" "$color"; done <"$root/reviewer.palette"
palette replay_restored
cmp "$root/parent.palette" "$root/replay_restored.palette"
terminal_close
[[ $(requests) == "$before" ]]
