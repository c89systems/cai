# CAI examples

Run `make -C examples help` for the build-and-run targets and their options.
The [project README](../README.md) includes complete C and Lua programs for
core inference and application embedding.

Most inference examples use `OPENAI_API_KEY` or `OPENROUTER_API_KEY`. Several C
programs also show how to read a dotenv key before opening a client. Lua
runners build the local modules and LuaRocks dependencies. For offline checks,
run `make example-smoke-local`.

## Start with a client

| C target | Lua target | Demonstrates |
| --- | --- | --- |
| `run-basic-response` | `run-lua-basic` | Create a client and run a response |
| `run-streaming-text` | | Stream response text |
| `run-conversation-handles` | `run-lua-conversation` | Keep a provider conversation across turns |
| `run-history-export` | | Export an agent's captured history |
| `run-session-state` | `run-lua-session-state` | Save and restore session continuation state |
| `run-openrouter-response` | | Configure a compatible Responses provider |

```sh
make -C examples run-basic-response
make -C examples run-lua-basic
```

## Embedding an agent

The [C application host](app.c) and [Lua application host](app.lua) call the
application facade with ordinary CAI arguments. Use this layer for CAI's
workspace ownership, terminal UI, Pouch and managed login.

`run-smith-terminal` and `run-lua-smith-terminal` use the core runtime. They show
tool and subagent events, steering, queued prompts and review reports. The C
host polls input and runtime wakeups together. The Lua host reads input
synchronously. Their source shows how each host presents events and handles
its commands. Set `CAI_SMITH_ARGS=-v` or `-vv` for lifecycle logging.

`run-terminal-chat` and `run-lua-terminal-chat` show streamed output and
optional tool registration. Set `CAI_TERMINAL_CHAT_API_KEY=1` for API-key mode.
Set `CAI_READ_TOOL_DIR` and `CAI_EXEC_TOOL_DIR` to select the file and command
roots. With the Make runners, explicitly empty values disable those tools.
`run-mike-mind` demonstrates a self-contained terminal agent with a custom
developer prompt and stable prompt-cache key.

## Codex authentication in standalone examples

Set `CAI_CHATGPT_AUTH_JSON` to an explicit Codex `auth.json` path for standalone
ChatGPT terminal examples. The C and Lua login examples demonstrate a loopback
OAuth callback using an explicitly selected Codex file. They print the URL for
you to open and can write the selected file. Use `cai --login` for a managed
login in Pouch. [Providers and credential storage](../docs/providers.md)

```sh
make -C examples run-smith-terminal CAI_CHATGPT_AUTH_JSON="$HOME/.codex/auth.json"
CAI_TERMINAL_CHAT_API_KEY=1 make -C examples run-lua-terminal-chat
```

## Tools and servers

- `run-mcp-server` serves registered tools over loopback HTTP. See the [MCP server example](mcp-server/README.md) for request probes.
- `run-smhi-weather` demonstrates a model calling a forecast tool. Set `CAI_SMHI_LOCATION` to select a location.
- `run-searxng-search` demonstrates the SearXNG tool. Set `CAI_SEARXNG_QUERY` and point it at a running instance.

The [agent authoring skill](skills/cai-agent-authoring/SKILL.md) describes the
application's stored-agent source layout.
