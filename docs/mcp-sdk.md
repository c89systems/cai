# MCP SDK

`libcai` provides protocol handling for an MCP host and a client that can
connect to a remote server. The server API accepts request bodies and returns
responses through caller-provided transport boundaries. The client exposes
server capabilities and can register selected tools with a CAI agent.

Use `cai/mcp.h` for transport, ownership and callback contracts. The source
examples include an MCP server. For a managed application connection, see
[MCP configuration](mcp.md). [Examples](https://github.com/c89systems/cai/blob/trunk/examples/README.md)
