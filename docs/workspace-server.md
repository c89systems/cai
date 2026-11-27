# Workspace ownership and attachments

A workspace owner runs the active session and holds authority over its runtime,
accepted input and stores. Frontends attach through the workspace Unix socket.
A saved session has a durable ID. An active session binding also has a
connection-visible epoch, so stale requests cannot silently act on a new session.
[Application server](application-server.md) · [Application client](application-client.md)

## Lifecycle and control

The executable can discover an owner or start one when needed. Owners restore
the selected session before announcing readiness. A persistent owner can run
without attachments. Terminal control and shared input permissions are
negotiated by the owner. Drafts remain in their respective frontends.
[Process handoff](workspace-process.md) · [Terminal attachment](terminal-attachment.md)

## Browser frontend

`cai --web` enables the loopback Web UI. `cai --headless --web` runs it
without a local terminal. `/webui` shows the URL or listener status.
The browser shares the workspace session, queue and transcript.
`/browser_shell on` enables browser PTYs for the owner.
`/browser_shell off` closes them and disables access.
[Terminal and browser](terminal.md)

## Protocol surfaces

The core C transport provides framed CBOR and nonblocking socket I/O.
Use the typed client for application messages. The public headers define
call and callback contracts. The guides below describe the role of each
channel.

- [Startup requirements](workspace-wire-claims.md) check owner compatibility.
- [Queue](workspace-wire-queue.md) and [producer settlement](workspace-producer-delivery.md) carry input and receipts.
- [Status](workspace-wire-status.md) and [catalogs](workspace-wire-catalog.md) provide presentation metadata.
- [Transcript](workspace-wire-transcript.md) and [prompt recall](workspace-wire-history.md) provide distinct history views.
- [PTY transport](workspace-wire-shell.md) and [live shell output](workspace-live-output.md) carry shell interaction and output.

[Workspace commands](workspace-commands.md) · [Batch attachments](workspace-batch.md) ·
[Networking](networking.md)
