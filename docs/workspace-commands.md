# Workspace command execution

The owner classifies admitted commands, applies them at the appropriate work
boundary and records command and result events with a common identity.
Frontends can display the results live or during replay. The model context
and operator command output are separate projections.

Some requests delegate frontend-specific work such as an editor or terminal
handoff. The typed observation channels carry that outcome to the initiating
attachment. [Command policies](interactive-command-audit.md) ·
[Transcript](workspace-wire-transcript.md)
