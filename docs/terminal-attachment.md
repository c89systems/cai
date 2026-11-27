# Terminal attachment

The terminal frontend owns the editor, draft and presentation. It attaches to
the workspace owner for admission, status, transcript and runtime actions.
Starting a local app and attaching to an existing owner use the same
application client protocol.

An attachment follows the owner's current session binding. Switching sessions
changes that binding. Detaching can leave accepted work to drain according
to the owner's lifetime policy. Persistent owners may remain available
afterward. [Workspace ownership](workspace-server.md) · [Process handoff](workspace-process.md)

## Terminal handoff

The editor can hand the terminal to a workspace shell or a pager. Private
shell output is ephemeral. Shared shell output follows the recording policy
selected by the user. [Shell transport](workspace-wire-shell.md) ·
[Terminal guide](terminal.md)
