# MCP connections and ChatGPT apps

A stored agent can configure named MCP servers and choose which are enabled.
A connection supplies tools and can expose resources, prompts and other MCP
capabilities. The runtime may keep large tool catalogs deferred until
discovery needs them.

Use `/mcp` to inspect configured connections and `/tools` for the active
capability inventory. Check the generated INI template for server settings.
ChatGPT apps can use stored ChatGPT credentials with a separate inference
provider. [Providers](providers.md) · [MCP SDK](mcp-sdk.md)
