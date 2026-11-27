# Live shell output

A pipe command such as `!COMMAND` runs on the workspace owner. Subscribers
can see incremental output while the command runs. The saved session keeps
the configured tail for recall and replay. A later attachment can recover
the durable tail after the command settles.

User shell context policy controls which retained results go to the model.
[Shell transport](workspace-wire-shell.md) · [Terminal shell use](terminal.md#shell-commands-and-handoff)
