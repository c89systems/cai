# Documentation

The [project README](../README.md) maps the libraries and application.
For current flags, slash commands and settings, use `cai --help`, `/help` and
`cai --dump-config`. The installed headers are the reference for C interfaces.

## Use the application

- [Terminal](terminal.md) covers input, steering, reviews, goals and attached workspaces.
- [Configuration](configuration.md), [providers](providers.md) and [stored agents](stored-agents.md) cover identity, authentication, storage and execution policy.
- [Sessions](sessions.md), [appearance](appearance.md) and [troubleshooting](troubleshooting.md) cover saved work and operator feedback.
- [Tools](tools.md), [MCP](mcp.md), [Chrome](chrome.md), [skills](skills.md) and [plugins](plugins.md) cover capabilities.

## Embed CAI

- [C SDK](c-sdk.md), [runtime](runtime.md), [Lua](lua.md) and [MCP SDK](mcp-sdk.md) cover core embedding.
- [Application facade](embedding.md), [owner](application-server.md), [client](application-client.md) and [utilities](application-utilities.md) cover application integration.
- [Lua owner](lua-workspace-owner.md) and [Lua attachment](lua-workspace-client.md) cover the corresponding Lua layers.

## Systems

- [Workspace ownership and protocol](workspace-server.md) connects attachment, command, queue and transport guides.
- [Session journals](journal.md) and [exports](workspace-export.md) describe saved state and projections.
- [Networking](networking.md), [messaging](agent-messaging.md), [shared context](context.md) and [kanban](kanban.md) cover collaboration and shared storage.
- [Development](development.md), [model metadata](model-metadata.md) and [benchmarks](benchmarks.md) cover maintenance and verification.
