# Workspace shell transport

The TUI opens one private PTY per authenticated attachment on the workspace owner. The `PTY` record uses the existing CBOR connection, with a nonzero attachment-local terminal ID in the request field and zero session, sequence and stream fields. Its payload is `[operation, a, b, share, first, last, bytes]`.

`OPEN` (0) supplies rows, columns, an optional terminal type and the explicit share flag. The owner returns `READY` (5). `INPUT` (1) and `OUTPUT` (7) each carry up to 4096 raw bytes. `INPUT_DONE` (6) and `CREDIT` (3) replenish one chunk in the corresponding direction after consumption. `RESIZE` (2) supplies the new rows and columns. `CLOSE` (4) asks the owner to terminate and reap the PTY. `EXIT` (8) reports the normalized exit code in `a` (256 if unavailable), an error indicator in `b`, and an optional diagnostic. For shared shells it also reports the committed journal range in `first` and `last`. Unused fields are zero or empty.

The owner uses its own shell, workspace and effective environment. Private output is ephemeral. `/shellshare` and `!sh+` require the controller and opt into the existing bounded-tail capture on the owner. Model work and the other attachment channels continue during private shell handoff.

## Native recording API

Host applications may also submit a recording produced by a frontend-owned terminal through the separate `USER_SHELL` recording API.

`USER_SHELL` carries the authenticated session epoch, original authority
generation, nonzero request ID, and zero envelope sequence/stream fields.
Its definite CBOR array is:

```
[operation, recording, sequence, exit_code, duration_ms, bytes]
```

BEGIN (0) supplies 1..8192 command bytes without NUL. Recording/sequence are
zero; the accepted request ID becomes the attachment-local recording ID.
WRITE (1) supplies at most 4096 arbitrary bytes, including NUL. FINISH (2)
supplies no bytes, an exit code in 0..255 and monotonic duration milliseconds.
WRITE/FINISH name the original recording and next consecutive sequence,
starting at 1. The owner checks authority, binding, context, increasing request
IDs and exact recording order before consuming a completed frame.

Each operation receives a shell RESULT before another chunk is submitted.
The PTY relay retains at most one 4 KiB chunk and drives progress through its
descriptor callback. It never blocks inside a Softline callback, accumulates
complete output, spools it, or opens an SDK client. BEGIN/FINISH handshakes run
outside editor/relay callbacks, service visited owners, and have a ten-second
acknowledgement deadline. Native queue synchronization after return remains
asynchronous; its completion notice precedes transcript catch-up once input is
usable again.

Acknowledgement means owner consumption, not persistence of raw output. The
runtime incrementally sanitizes its configured rolling tail. Only FINISH saves
the tail and tagged user-role context; discarded raw prefixes are neither
journaled nor logged. Unknown operations are not retried under new authority.
Disconnect, revocation and context closure finalize an interrupted capture
with exit 129 and elapsed owner time, releasing its hold on new model turns.
Only the frontend stops/joins its actual process; no PID crosses this protocol.

C clients call `cai_app_client_shell`, observe `CAI_APP_CLIENT_SHELL_RESULT`,
and copy named status/recording/range metadata with
`cai_app_client_get_shell_result`. The private RESULT encoding uses its generic
revision/token slots for journal range endpoints, not queue capabilities.
`cai_agent_runtime_user_shell_range` obtains that range without a journal read.
Lua exposes `client:shell{...}` and `client:get_shell_result()` using binary
strings and decimal identities.

Immediate catch-up suppresses only shell records in the local PTY's acknowledged
range. Interleaved assistant/tool entries remain visible. Unknown range ends
stop at that recording's completion. Other attachments and later restarts show
the saved tail through the shared UTF-8/control sanitizer. These presentation
ranges never alter the journal or its cursor.

Tests cover binary chunks, malformed metadata, sequence rejection, takeover,
disconnect cleanup, bounded-tail context, storage-client count, PTY backpressure,
restart/export, split C1 controls and interleaved-message preservation.
