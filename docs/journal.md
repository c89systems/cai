# Session journals

The journal is a durable record of a session's inputs, state and execution
events. The application uses encrypted Pouch storage by default. Embedders
can supply storage through core interfaces. The workspace owner coordinates
changes to the active session. [Configuration](configuration.md) · [Workspace ownership](workspace-server.md)

Model continuation, console replay, prompt recall and export serve different
consumers. Replay describes observed work. Recall serves the editor. Model
history supplies context to the next inference request. The export reads the
saved session with its recorded agent activation and instructions.

Trim and compaction change the retained view of history while preserving
a consistent session. See [Sessions](sessions.md) for operator commands and
[Native export](workspace-export.md) for the export boundary.
