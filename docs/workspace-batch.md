# Batch attachments

Batch execution submits work through the same owner and accepted-input queue
as the terminal. The batch client correlates completion with the submitted
work identity. That lets it wait for its own turn, command or review even
while other work uses the workspace.

The batch adapter writes the final response or requested command output
through the configured output channel. Utilities such as offline export
use the separate maintenance path. [Terminal guide](terminal.md) ·
[Workspace commands](workspace-commands.md) · [Utilities](application-utilities.md)
