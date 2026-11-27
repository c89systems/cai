# Tool execution and display

The agent runtime combines enabled file tools, managed terminal commands,
MCP, provider-hosted capabilities and optional native or loadable tools.
Use `/tools` to inspect the active inventory. Capabilities depend on the
agent definition and provider. [MCP](mcp.md) · [Plugins](plugins.md) · [Patch tool](patch-tool.md)

## Tool policy

The runtime's execution policy controls access for the built-in local tools.
YOLO allows enabled file tools to work with paths permitted by the host
account and disables CAI's command environment filtering. Tool enablement
and runtime limits are separate. [Execution policy](configuration.md#execution-policy)

## Managed commands and presentation

The model can start a managed command and use its process session for later
input and output. Commands can finish during the tool call or yield while
the process stays available. Terminal receipts summarize tool actions, and
`/output` controls how much detail is displayed. User-entered shells are
described in the [terminal guide](terminal.md#shell-commands-and-handoff).

C hosts can register tools through the core SDK. The public tool headers
define input/output ownership, cancellation and limits. `cai/display.h`
provides tool presentation for a host that wants it.
