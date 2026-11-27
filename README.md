# CAI

CAI is a C and Lua SDK for building agents, with a terminal and browser
application built on the same runtime. It supports streamed inference, tool
calls and durable sessions. An embedder can use the core SDK alone, run a
workspace backend, attach a custom frontend, or embed the terminal application.

## Build and run

From a checkout on a supported Linux development host:

```sh
make build-cli
build/debug/cai --help
```

Use `cai` from your PATH or substitute the built executable in the commands
below. Log in for the default ChatGPT provider or configure an API-key provider.
Approve the project directory on first use and start an interactive session.

```sh
cai --login
cai -y -C /path/to/project
```

Use `/help` and `/status` in the terminal. `cai -N` starts a fresh session,
`cai -R` lists resumable sessions, and `cai -n -i 'Summarize this project'`
runs a prompt in batch mode. `cai --dump-config` prints the current settings
template. [Build and SDK installation](docs/development.md) ·
[Providers and authentication](docs/providers.md) · [Terminal](docs/terminal.md)

## Libraries and application

| Component | Responsibility |
| --- | --- |
| `libcai` | Provider authentication and transport, streamed responses, agent and session APIs, runtime, tools, MCP, and interfaces for storage and workspace transport. |
| `libcai_app_server` | Workspace owner with application configuration, concrete storage, queue and command execution. Embeds without a terminal UI. |
| `libcai_app_client` | Typed Unix-socket client for attaching a frontend to an existing workspace owner. |
| `libcai_app` | Complete application facade for interactive, batch and maintenance runs. It composes the owner and client with Softline terminal editing and libmdf rendering. |
| `cai` | Executable with terminal, browser, batch and headless workspace modes. |
| Lua 5.5 modules | Bindings for the core SDK, application, workspace owner and typed client. |

A **workspace** is the directory that scopes work. A **session** is a saved
interaction. An **attachment** is a live connection from a terminal, browser
or SDK client. The workspace owner selects the active session and coordinates
accepted work across attachments. Sessions can outlive the owner.
[Workspace architecture](docs/workspace-server.md) · [Embedding](docs/embedding.md)

## Subsystems

| Area | What it provides |
| --- | --- |
| Inference and runtime | Responses and compatible Chat Completions, streaming, model settings, goals, reviews and subagents. [Runtime](docs/runtime.md) · [Providers](docs/providers.md) |
| Tools and instructions | File and command tools, Chrome integration, MCP, process and Lua tool packages, and skills. [Tools](docs/tools.md) · [MCP](docs/mcp.md) · [Plugins](docs/plugins.md) · [Skills](docs/skills.md) |
| Configuration and state | Named agent definitions and credentials, encrypted application storage, prompt recall, session replay, compaction, and Markdown or JSONL exports. [Configuration](docs/configuration.md) · [Stored agents](docs/stored-agents.md) · [Sessions](docs/sessions.md) |
| Collaboration | Workspace attachments, session messaging, shared context and kanban, and optional network prompt and event transport. [Messaging](docs/agent-messaging.md) · [Context](docs/context.md) · [Kanban](docs/kanban.md) · [Networking](docs/networking.md) |

Workspace approval controls where an agent may start. YOLO disables CAI's
local tool confinement and command environment filtering. Enabled tools then
use the host account's filesystem permissions. Tool availability is configured
separately. [Execution policy](docs/configuration.md#execution-policy)

## Documentation and source

[Documentation index](docs/README.md) · [C SDK](docs/c-sdk.md) ·
[Lua SDK](docs/lua.md) · [Examples](https://github.com/c89systems/cai/blob/trunk/examples/README.md) · [Development](docs/development.md)

Use the public headers in `include/cai/` for API signatures and ownership
rules. Use `cai --help`, `/help` and `cai --dump-config` for the current
operator interfaces. [MIT license](LICENSE).
