# Workspace ownership and attachments

A workspace owner runs one active session and coordinates its state, input and
tools. Terminal, browser and SDK frontends attach to that owner. The terminal
and batch executable discover or launch an owner. An explicit headless owner
can keep running after clients detach. The owner restores the selected session
before it accepts work. [Embedding](embedding.md)

## Input and command lifecycle

Drafts belong to each frontend. Admitted prompts and commands have stable IDs
in the owner's queue. The owner controls approval, cancellation, retry and
execution order. Ordinary turns begin at a whole-turn boundary. Steering can
join an active turn at an input boundary. A producer submitting work can report
that its delivery has settled before the item becomes eligible.

The typed socket protocol carries separate observations for receipts, status,
catalogs, transcript, prompt recall and shell interaction. A session switch
changes the binding epoch so an earlier request cannot act on the newly
selected session. Commands settle with their own identities. The batch adapter
uses those identities to wait for its own submitted work and write its result.
[Terminal commands](terminal.md) · [Session history](sessions.md)

## Terminal and browser

The terminal can hand control to an interactive shell or pager. Private shell
output stays with the attachment. For shared shell work, live observers can
follow output and later attachments can recover the recorded tail.
[Shell commands and handoff](terminal.md#shell-commands-and-handoff)

`cai -w [PORT]` or `cai --web [PORT]` enables the loopback Web UI. Omit the
port or use `0` to let a new owner pick one. When attaching, an explicit
nonzero port must match the owner's port. `cai --headless --web` runs the Web
UI without a local terminal. `/webui` shows the status and usage. Use
`/webui PORT` to start on a specific port. Use `/webui off` to stop it before
changing ports. `/webui on` reuses the port set by `/webui PORT` or `-w PORT`
for the lifetime of the workspace owner. Web clients share the owner's
session, queue and transcript. `/browser_shell`
reports interactive browser shell status. Use `/browser_shell on` and
`/browser_shell off` to change it.
[Network prompts and events](networking.md)
