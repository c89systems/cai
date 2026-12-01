# MCP connections and ChatGPT apps

A stored agent can configure named MCP servers and choose which are enabled.
A connection supplies tools and can expose resources, prompts and other MCP
capabilities. The runtime may keep large tool catalogs deferred until
discovery needs them.

Use `/mcp` to inspect configured connections and `/tools` for the active
capability inventory. Check the generated INI template for server settings.
ChatGPT apps can use stored ChatGPT credentials with a separate inference
provider. [Providers](providers.md) · [MCP SDK](mcp-sdk.md)

## Forms and tool approvals

When an MCP server requests input, CAI shows which server sent the request
and lets you review, edit, decline, or cancel it. In the terminal, press
**Alt+A** to review a pending request. In the WebUI, select it from the
request list. For a URL request, check the displayed host and full address,
open it in your browser, then choose **Continue**.

Set `require_tool_approval = true` in a server's `[mcp.NAME]` section to
review the tool name and arguments before CAI sends the call. A server may
then ask its own question during the approved call. The
`approval_timeout_ms` setting gives each interaction two minutes by
default. Approval requires an attached frontend with workspace control
or an authorized shared WebUI. Unanswered approvals expire.

Set `protocol_version = "2026-07-28"` in `[mcp.NAME]` for a server that
uses `input_required`. The same forms collect the server's inputs, and
CAI sends the answers as a continuation of the original request.
