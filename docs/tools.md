# Tool execution and display

The agent runtime combines enabled file tools, managed terminal commands,
MCP, provider-hosted capabilities and optional native or loadable tools.
Use `/tools` to inspect the active inventory. Capabilities depend on the
agent definition and provider. [MCP](mcp.md) · [Plugins](plugins.md) · [Patch tool](#apply-patch)

## Local clock

The Smith runtime provides `curr_time` and `sleep` with `chatgpt` and `siwc`.
Both work with the terminal disabled. `sleep` takes an integer `duration_ms`
from 1 through 43,200,000 (12 hours). It holds the current tool round without
making inference requests and returns `elapsed_ms` and `interrupted`.

Alt-Enter wakes the wait and steers the active turn. Enter queues a later
turn. Esc cancels the active turn. A wait ends with its runtime and does
not schedule future work.

## Tool policy

The runtime's execution policy controls access for the built-in local tools.
YOLO allows enabled file tools to work with paths permitted by the host
account and disables CAI's command environment filtering. Tool enablement
and runtime limits are separate. [Execution policy](configuration.md#execution-policy)

Models can request several tools in one response. CAI executes them in
response order by default. Enable `[agent] parallel_tool_execution` to let up
to four consecutive built-in `read_file` and `list_files` calls run at once.
Shell, patch and other tools execute exclusively, after earlier calls finish
and before later calls begin. Results retain response order in both modes.

Call counts per response are unrestricted by default. Set
`[agent] max_tool_calls_per_round` for ordinary turns or
`diagnostic_max_tool_calls_per_round` in the same section for diagnostics.
Zero leaves the corresponding count unrestricted. If a response exceeds its
limit, CAI supplies a skipped result for every call in the response and stops
the turn.

## Managed commands and presentation

The model can start a managed command and use its process session for later
input and output. Commands can finish during the tool call or yield while
the process stays available. Terminal receipts summarize tool actions, and
`/output` controls how much detail is displayed. User-entered shells are
described in the [terminal guide](terminal.md#shell-commands-and-handoff).
Exclusivity covers the tool call. A managed process that yielded can keep
running while later calls execute.

C hosts can register tools through the core SDK. The public tool headers
define input/output ownership, cancellation and limits. `cai/display.h`
provides tool presentation for a host that wants it.

## Apply patch

The patch tool locates edits by context and respects the active file access
policy. Provide enough surrounding text to identify the destination. If a
patch fails, read the current file before revising it.
