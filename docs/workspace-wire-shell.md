# Workspace shell transport

A frontend can request a PTY on the owner through its workspace attachment.
The protocol relays input, output, resize and close events. The owner
supervises the process and enforces the attachment's authority and lifetime.

A private interactive shell has an ephemeral stream. Sharing is explicit
and uses a saved recording. Pipe-command output is a separate transcript
surface. [Live shell output](workspace-live-output.md) ·
[Terminal shell use](terminal.md#shell-commands-and-handoff)
