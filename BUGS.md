# Open issues

Resolved reports are available in Git history.

## BUG-075: Live answer occasionally loses its two-column margin

- **Status:** open, not reproduced; investigation stopped at the user's request.
- **Reported:** default theme, directly in a terminal, during live generation.
  Following reasoning, the answer beginning "Yes—the API..." and subsequent
  paragraphs appeared at column zero instead of the normal two-column margin.
- **Evidence:** real-PTY probes against native Debug and static musl preserved
  the margin at widths 48, 100 and 120, with fragmented reasoning/answer text,
  bold spans and code blocks. Further probes covered prior tool output,
  subsequent turns, session resume and editing a draft during generation.
  Captured terminal writes positioned the answer at column three as expected.
  No cause has been established in CAI, libmdf or Softline; no rendering fix
  was applied.
- **Next evidence:** a raw terminal recording of an affected run, so emitted
  indentation and cursor movements can be examined together.

## BUG-071: Session startup repeats expensive journal reads

- **Status:** improved; combining recovery traversals remains open.
- **Evidence:** the existing session `dbgtfervs68i52ohr8gg` took 4.38 s
  to resume with compressed storage and console replay disabled, versus 3.58 s
  after converting a separate copy to uncompressed storage. Rendering the last
  ten turns took 6.35 s with compression. These are single warm-host samples,
  not stable benchmark thresholds. Reducing logging to warnings still took
  4.33 s. Existing startup logs also place most delay after Pouch open.
- **Investigation:** restore reads the ordered journal, runtime recovery reads
  events again, and selected console replay performs another read. A separate
  syscall-counting run without console replay or verbose logging observed
  582,605 seeks, 148,486 positional reads and 23,171 descriptor duplications.
  Profiling overhead makes its elapsed time unsuitable for comparison.
  Compression alone did not explain the latency.
- **Resolution:** read mixed entries directly, discard commit state through a
  bounded parser sink, and retain sparse transient native-position hints for
  console-tail replay. Context restore still precedes event recovery so final
  trim visibility and commit watermarks are authoritative. No new persisted
  cache, snapshot, store client or producer thread.
- **Verification:** native range/parser regressions, large commit strings,
  stale/cross-session bounds, replay/export checks, and the real static musl
  binary. Controlled ten-turn startup improved from 6.18 s to 3.94 s; CPU time
  fell from 6.04 s to 3.78 s.
- **Remaining:** context restoration runs once, but event recovery still makes
  a separate ordered pass before selected console replay. The later metadata
  ownership fix in BUG-072 removes streaming lease churn; real startup remains
  about 4.8 seconds. Complete UI/backend separation is also future work.

## BUG-064: libmdf corrupts escaped emphasis in literal Markdown text

- **Status:** upstream issue; independently reproduced with one complete input
  and no CAI/Softline involvement. Tool diagnostics now use quoted code, which
  preserves literal text. Ordinary escaped metadata can still be affected.
- **Evidence:** local ignored report
  `stash/libmdf-0.17.0-escaped-emphasis.md`; the live MCP diagnostic integration
  test verifies literal punctuation in the chosen diagnostic presentation.

## BUG-061: Long delay after switching models, before request dispatch

- **Status:** open; no context compaction found in the reported interval.
- **Evidence:** session `dbgtfervs68i52ohr8gg`, 2026-10-28: model changes to
  `gpt-reserve` at 19:02:24 and `gpt-6.1-sol` at 19:02:31 were committed.
  The `hello` turn started at 19:02:33; the WS request-start log appeared at
  19:03:33 with 1,124,954 request bytes, followed by handshake at 19:03:34 and
  answer at 19:03:39. There were no context-compaction events in that interval.
- **Remaining investigation:** isolate preparation, serialization and auth
  work before transport dispatch. The existing log does not identify which
  operation consumed the minute; do not attribute it to compaction or Pouch.
- **Related UI fix:** automatic compaction now uses the gray `Compacting
  context` status, like manual compaction, and clears it on success, failure
  or cancellation. The focused mock-provider test checks these outcomes and
  continued `/status` responsiveness without live inference.
- **Related runtime fixes:** automatic preflight compaction honors turn
  cancellation. A failed or cancelled preflight consumes its handled input
  durably, so reopening does not unexpectedly resubmit it. The same test
  verifies reopening without additional provider requests.

## BUG-031: Browser control remains visible after turn completion

- **Status:** explicit detach cleanup implemented; real-browser confirmation
  pending.
- **Reported:** the extension's cursor remains visible after CAI finishes,
  including after the user cancels browser debugging.
- **Evidence:** the supplied OpenAI browser client calls detachAllTabs before
  turnEnded. CAI previously sent only turnEnded, including its orphan-client
  cleanup path. The fixture exposed retained tab attachments at turnEnded.
- **Resolution:** the native host tracks successful attaches, deduplicates tab
  IDs and detaches those tabs before forwarding turnEnded. Normal completion,
  failure/cancellation and disconnected clients share that cleanup path.
  Already-detached errors cannot skip other tabs or final ownership release.
  Only CAI's tracked tabs are targeted; keep/deliverable handling remains with
  the extension. The whole sequence has one five-second budget.
- **Verification:** fixture coverage includes several tabs, repeated attaches,
  explicit detachment, client abandonment and user-detach notifications with
  detach errors. Physical extension cursor behavior still requires confirmation
  on the user's Chrome installation.

## BUG-030: Chrome attachment disconnects on omitted void results

- **Status:** compatibility fix implemented; real-browser confirmation pending.
- **Reported:** tab listing/opening and the extension's control arrow work,
  but attachment fails with `Chrome native host disconnected during a frame`
  and `EOF`, preventing screenshot retrieval.
- **Reproduction:** the production native-host fixture produces the same EOF
  after successful tab listing when an attachment success reply omits `result`.
  The supplied OpenAI browser transport accepts such replies as JavaScript
  `undefined`; the prior fixture always emitted explicit `result: null`.
- **Resolution:** normalize omitted success results to JSON null only for
  pending void-capable methods, in both host and client. Preserve ID checking,
  result requirements for identity/tab data, and error validation. CDP replies
  may be void, but screenshots must still contain image data.
- **Verification:** exercise omitted results, failures and malformed replies,
  notifications and reverse heartbeats, plus the native-host/CLI screenshot
  flow and Lua runtime. The reported browser's actual reply has not been
  captured; this proves the reproduced failure mode rather than every possible
  cause of a native-host disconnect. A running host must restart to use the fix.

## BUG-026: Routine Pouch compaction cleanup appears as failure warnings

- **Status:** investigated; upstream diagnostic improvement needed. No
  functional compaction failure was confirmed in this incident.
- **Evidence:** compaction completed at 13:09:02 with three obsolete artifacts
  awaiting deletion. The derived index was deliberately invalidated and rebuilt
  successfully on reopening at 13:11:39. The 15-minute deletion grace period
  does not promise cleanup at that deadline; background maintenance defaults
  to a 30-minute interval.
- **Verification:** an isolated copy of the reported store reopened and listed
  sessions without errors. Both existing CAI compaction/recovery checks passed,
  including byte-for-byte exports, credentials, keys, and resumed context.
- **Upstream report:** compaction diagnostics (historical report preserved in Git history)
  identifies the duplicate warning sites and the misleading `records` field.
  No liblockdc source or original user storage was modified.

## BUG-019: libmdf drops escaped punctuation in headings and plain paragraphs

- **Status:** upstream issue; reproduced independently of CAI's feed.
- **Reproduction:** libmdf 0.15.0, ANSI format, width 60, ANSI off; set a plain
  output sink, feed `### Full \*literal\* title\n` one byte at a time, then
  finish the document. Output is `### Full *literal title`, losing the second
  literal asterisk. The plain-paragraph variant also loses it.
- **Scope:** CAI generates valid escaped Markdown. A bold subtitle preserves
  both literal asterisks, and is used for the todo detail view. No upstream
  source or dependency pin was modified.

## BUG-007: Codex global instructions appear missing after session replay

- **Priority:** high.
- **Status:** reopened after another report on an older session. Request
  capture tests include current files after resume, but the reported omission
  has not been reproduced. `/status` now reports CAI global, Codex global and
  repository files actually captured in the current agent instructions. This
  evidence is read from libcai, not inferred from configuration or file existence.
- **Reported:** enabling `[agent] codex_agents_md = true` in `config.ini` does
  not appear to load the global Codex `AGENTS.md` when resuming a session.
  The user confirms restarting CAI after editing the configuration.
- **Required behavior:** current startup flags, environment, and `config.ini`
  determine configuration; there must be no pouch-backed CAI configuration
  overriding them. Load CAI's global instructions, then
  `${CODEX_HOME:-$HOME/.codex}/AGENTS.md` when enabled, then ancestor/workspace
  instructions. Resuming session state must not suppress current global
  instructions or restore a stale instruction snapshot over them.
- **Verification:** capture actual provider requests for fresh and resumed
  sessions, enabling/disabling compatibility between invocations, changed
  instruction contents, default versus explicit `CODEX_HOME`, and configured
  CAI global instructions. Inspect pouch document kinds and replay to establish
  whether configuration or old instructions are overriding current settings.
- **Current evidence:** static musl request-capture tests pass for Responses
  and Chat Completions: enabling compatibility on an existing encrypted
  session, edited instructions, explicit CODEX_HOME, and disabling it
  again all affect the actual outbound instructions. The reported real-session
  case was still unaccounted for at that stage; those passing probes alone
  did not close the report.
  The CLI pouch adapter stores sessions, scope coordination, and credentials;
  it does not supply CAI startup configuration.
- **Added evidence and diagnostics:** current instructions also survive saved
  model selection and configuration-driven `CODEX_HOME`. `CAI_CODEX_AGENTS_MD`
  now follows CLI > environment > INI precedence, including an explicit
  `--no-codex-agents-md` override. The log records each global instruction
  source, resolved path and loaded byte count, or that the file is absent.
  File-open errors include the path and OS reason. No replay suppression or
  configuration stored in pouch was found. At that stage the reported
  real-session discrepancy remained open pending the follow-up below.
- **Follow-up evidence (2026-10-16):** a local provider fixture captured fresh
  and resumed requests using the actual user `config.ini` and Codex global file,
  with isolated state/cache paths. Both requests contained the complete current
  global file, and logs confirmed its resolved path and loaded bytes. The last
  available real-session startup was at 13:43:44 on October 15; the configuration
  file was modified at 13:43:58, after that startup. This log therefore cannot
  demonstrate instruction loss after enabling the setting. No live provider
  request or user-store mutation was needed for the probe.
- **Coverage/diagnostics:** C CLI capture now also covers interactive `/resume`,
  re-reading changed instruction files while retaining startup settings. Lua
  covers exact resume and enabling/disabling Codex instructions for both wire
  protocols. Logs explicitly identify disabled Codex compatibility; an existing
  empty global file is distinguished from an absent file. Configuration edits
  require a restart. The original subjective model report was not reproduced;
  current outbound requests are verified rather than inferring behavior from
  whether an assistant says it read an instruction.
- **Behavioral reproduction and resolution (2026-10-17):** the user's check
  was asking "Who am I?", expecting the production-executive role stated in
  the global file. Live `gpt-6-luna` with medium reasoning recognized that role
  in a fresh CAI session, but answered generically after resuming a
  session originally created with Codex instructions disabled. Logs still
  showed the complete 13,961-byte file loaded. Codex 0.162.0-alpha.18 recognized
  the role after adding the same file and resuming an equivalent session.
- **Fix and evidence:** libcai now identifies each loaded source as AGENTS.md,
  frames its complete contents in an `INSTRUCTIONS` block, and explicitly
  identifies it as the current user's instructions and working context,
  including stated role/preferences. File order and instruction authority are
  unchanged; model switches retain the framing. The live CAI disabled-to-enabled
  resume case now answers "You're the production executive for this workspace".
  These observations establish the reported behavioral improvement, rather
  than proving the previous generic answer meant that loading failed.
  Native prompt/review/model-switch tests, full multi-chunk file capture over
  both wire protocols, interactive resume, and Lua resume checks pass.
  Local live evidence is in `build/cai/agents-live-resume-probe.log`,
  `build/cai/codex-agents-live-probe.log`, and
  `build/cai/agents-framing-live-probe.log`. Auth copies and fixture state were
  isolated; no user session or original credential file was changed.
- **Compaction hypothesis (2026-10-19):** not reproduced. A native wire-level
  regression loads real CAI global, Codex global and workspace AGENTS.md files,
  a skill catalog and a developer extension. Both Responses and Chat Completions
  retain them in ordinary requests after rejected and successful compaction.
  Exporting compacted state and importing it into a newly constructed Smith
  agent sends the updated global file, without restoring its old contents.
  Runtime request assertions also preserve the active instruction extension
  during automatic compaction at a tool boundary and immediately after resume.
  Compaction replaces session history, not the separately retained active
  instructions; it does not reload edited files from disk. These request checks
  establish delivery, not whether a model follows every supplied instruction.
  The latest user-reported behavioral discrepancy remains unaccounted for.
