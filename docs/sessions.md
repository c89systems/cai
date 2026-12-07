# Sessions, history and exports

Running `cai` normally resumes the latest saved session for the workspace.
Use `cai -N` for a fresh session, `cai -R` to list resumable sessions, and
`cai --resume ID` to select a saved one. In an attached workspace, use `/new`
or `/resume`. [Workspace ownership](workspace-server.md)

## History

The application journal retains input, state and execution events in Pouch.
Replay shows observed work. Prompt recall serves the editor. Continuation
supplies model context. Each uses a different view of the saved session.

Retention controls how long inactive sessions remain. `/trim` removes recent
history. `/revert_last` cancels active work and restores the last user prompt as
an editable draft when the session can be trimmed. `/compact` reduces model
context. Use `/help` for command arguments.

## Export and import

`cai --export ID` reads the saved journal and writes Markdown and resumable
JSONL. `cai --import FILE` imports JSONL into a new session. The same projection
serves `/export` from an attached workspace. Exports reflect the recorded agent
activation and instructions. They carry session history and omit stored
login credentials. [Credential storage](providers.md#credential-storage)
