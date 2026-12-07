# C SDK

`libcai` provides the provider client, agents and sessions, streaming
interfaces, tools and the agent runtime. The core can be used without the
application frontend or liblockdc backend.

## Linking

Start with `cai/cai.h`. Use the installed CMake package `cai` or pkg-config
module `cai`. The build exports both static and shared targets when enabled.
Keep the library and its dependency SDKs on the same target and ABI.
[Development](development.md)

## Clients, agents and sessions

The client owns provider transport and credentials. An agent defines model and
tool behavior. A session tracks the interaction and its continuation. Use
response and stream APIs directly for low-level integration or use the
[agent runtime](runtime.md) for queued work, goals, tool execution and events.

Choose buffered responses or callback/sink-based streaming according to the
consumer. Follow the public headers for lifetimes of borrowed data and receiver
cleanup. The example programs demonstrate C and Lua setup. [Examples](https://github.com/c89systems/cai/blob/trunk/examples/README.md)

## Authentication and transport configuration

Configure provider authentication and transport on the client. The low-level
SDK accepts explicit OAuth, API-key and endpoint configuration. Application
login and stored agents are provided by the application facade.
[Providers](providers.md) · [Embedding](embedding.md)

## Related guides

[MCP SDK](mcp-sdk.md) · [Plugins](plugins.md) · [Sessions and history](sessions.md)
