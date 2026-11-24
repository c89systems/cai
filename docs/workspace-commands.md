# Workspace command execution

Commands use the session's existing input queue, policy inventory and
handler. Admission, edit/cancel, claim and safe-boundary selection remain in
the backend. A server never runs a second interpreter or creates a renderer.

The headless owner records replies as execution chunks outside model context:

| Kind | Meaning |
| --- | --- |
| `command.input` | Original accepted command, before execution. |
| `command.markdown` | Streamed Markdown reply; each field ends explicitly. |
| `command.completed` | Synchronous handler succeeded. Asynchronous runtime controls still publish their own eventual status. |
| `command.failed` | Handler failed: lifecycle/code/HTTP status, followed by message, detail, provider code and request ID fields when available. |
| `command.frontend` | Hand off the original command to its originating frontend. |
| `command.handoff` | Close output in a session that is being left. |
| `application.markdown` | Owner-generated operator notice outside command dispatch. |

The call identity is `command:SOURCE_SESSION:PRODUCER:REQUEST:ITEM`.
These are the already-admitted queue identities, never
new request IDs. Replies reuse the same call identity across a context switch;
the execution record supplies the actual session receiving each chunk.
Large documents flow in bounded UTF-8 chunks without a complete document or
JSON accumulator. The runtime's existing journal serialization owns sequence
assignment and persistence. When an agent is publishing reasoning, an answer,
or a tool result, commands that write to the feed wait for that output block
to finish. The owner reserves the next safe output boundary through the
command reply so its echo and result stay together. This uses the existing
journal and allows read-only requests between blocks of the same response.
An active `/quit` or `/terminate` can detach without inserting a shared echo.

The document producer continues output after the accepted input record, at
execution-chunk boundaries and at document completion. This lets the frontend
show `/model` before its synchronous catalog request returns. The continuation
consumes at most 64 already-ready transcript spans per subscriber and attempts
nonblocking socket writes. It never reads requests, accepts peers, advances
authority/lifetime or dispatches another command. A slow subscriber keeps
ordinary bounded backpressure and ordered catch-up; production does not wait
for storage readers or socket credit. Short formatting fragments share the
execution writer's 4 KiB cadence instead of repeatedly flushing sockets.
Already-produced queue receipts precede transcript spans, so an executing
command disappears from the editable queue before its input is displayed.

Core hosts can use `cai_workspace_server_flush` for the same output-only
boundary. Flush failures mark only the affected peer; ordinary pumping reports
and detaches it. Application callbacks do not run inside this flush. Normal
`prepare`/`pump` still owns input, deadlines and lifetime changes.

Frontend-local theme/output preferences, quit, pager and terminal handoff are
delegated instead of executed by the server. A frontend may act only on a live
record addressed to its own producer, after verifying its current connection
and session. Replay displays history and never repeats frontend actions.
Other observers do not apply another terminal's theme or quit request. The
Softline command consumer now applies live actions from its own producer.
The terminal's delegation and verification are documented in [terminal attachment](terminal-attachment.md).

Backend commands keep the current native handler semantics, including context
selection, goals, inference settings, catalog queries, retention and shell
recording. Owner readiness watches reviews and ordinary user-shell processes
without Softline watches. Ordinary command errors become visible results and
leave the owner available for later work; persistence/allocation failures keep
their existing fatal handling.

The terminal and batch adapters consume the same semantic history from the
workspace owner. Observer queries and attachment-local theme/output commands
use the ordinary editable queue and delivery seams. One command inventory
defines delivery boundaries and observer eligibility: feed safety alone is
not permission to mutate shared state. Request-aware authorization receives
trusted attachment/producer identity and the current target. It permits edits
only to that observer's own read-only entries. New approval barriers, global
queue transitions, model input, unknown commands and mutation-shaped edits fail
at owner admission. The typed status/replay/catalog channels remain available
without submitting a command or acquiring control.

`cai_agent_runtime_execution_open` supplies the reusable core writer used by
this adapter. It copies metadata, accepts fragmented UTF-8, emits bounded chunks
to the existing journal, and requires an explicit finish. Closing abandons a
pending suffix; an append failure makes the writer unusable so an uncertain
append cannot be retried. It never adds operator output to model context.

Verification: `cai_tests.runtime_operator_execution` runs on a default-stack
worker and covers incremental emission, split UTF-8, explicit final/empty
records, abandoned suffixes and sticky append failures. The `server_commands`
scenario in `cai_app_workspace_server` uses real Unix sockets and aborting
renderer constructors. It verifies feed queries during a paused provider
response, settings held until a request boundary, failures followed by
successful commands, observer rejection, frontend delegation, shell and review
completion, and a `/new` reply replayed from the new session. Store-client
open counts must remain constant through these operations.

Backend bang commands publish [live-only output](workspace-live-output.md)
through the existing presentation subscription. Only their retained tail is
saved; observers and reconnecting clients never require a second output store.
`!sh` and `!sh+` select a frontend PTY only as exact commands. An invocation
such as `!sh script.sh` remains an ordinary backend pipe command.

`cai_cli_command_progress_native` and `cai_cli_command_progress_embed` gate a real
catalog response twice, verify the command receipt and editable draft before
release, and then verify the results and subsequent status queries. Only the
catalog parser policy is enabled for the loopback fixture; the owner, journal,
socket and both frontend entry points are production implementations.
`cai_workspace_server` separately proves output progress without admitting a
waiting connection/request, slow-peer isolation, ordered drain, deferred
write-error reporting and refusal to flush reentrantly on a default-stack
worker.
