# Troubleshooting

- Use `/status` to check the active provider, model, session, workspace and
  execution policy. Use `/log` to find the application log.
- Check the selected agent and its credentials after authentication errors.
  Workspace approval is a separate step. [Providers](providers.md) ·
  [Configuration](configuration.md)
- If an attachment cannot control input, check its role and the active
  workspace owner. [Workspace architecture](workspace-server.md)
- If work is queued, inspect the unfinished turn, pending approval or
  foreground command. [Input queues](workspace-server.md#input-and-command-lifecycle)
- Use a session export when sharing a reproducible history or comparing
  what was sent with what was presented. [Session export](sessions.md#export-and-import)
