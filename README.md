# CAI

CAI is a C and Lua SDK for building agents, with a terminal and browser
application built on the same runtime. It supports streamed inference, tool
calls and durable sessions. An embedder can use the core SDK alone, run a
workspace backend, attach a custom frontend, or embed the terminal application.

All CAI inference providers must deliver output as deltas while a response is
in progress. [Streaming requirement](docs/providers.md#streaming-requirement)

## Build and run

On x86_64 Linux, install the Release CLI and SDK under `~/.local`.

```sh
make install
~/.local/bin/cai --help
```

Use `PREFIX=/usr/local make install` to choose another prefix. See
[installation options](docs/development.md#sdk-installation-and-release)
for staging and directory overrides. Add `~/.local/bin` to your PATH to
run `cai` by name. Log in with Sign in with ChatGPT (SIWC), the default provider for
eligible ChatGPT plans, or configure an API-key provider.
Approve the project directory on first use and start an interactive session.

```sh
cai --login
cai --yes -C /path/to/project
```

Managed SIWC and Codex-compatible logins stay in encrypted Pouch. Starting a
session reads tokens into memory and refresh writes back to the same store.
Restricted managed commands on Linux require system Bubblewrap.
[Credential storage](docs/providers.md#credential-storage) ·
[Execution policy](docs/configuration.md#execution-policy)

Reusing Codex authentication, including its `auth.json`, in an independent
client falls outside OpenAI's official support. Continued availability is
uncertain, and users who choose CAI's `chatgpt` provider assume that risk.
[Providers and authentication](docs/providers.md#codex-authentication)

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

## Use the SDK from C

Install the CAI SDK and compatible dependency SDKs for the same target. Use
the pkg-config modules `cai` and `cai-app`. With a custom install prefix, include its
`lib/pkgconfig` and the dependency package directories in `PKG_CONFIG_PATH`.
Make the SDK's shared libraries visible to the runtime loader.
Use a compiler and runtime matching the SDK target.

CMake consumers can use `find_package(cai CONFIG REQUIRED)` and link
`cai::cai_shared` or `cai::cai_static`. The installed CMake and pkg-config files
describe the dependency requirements. The SDK's `share/cai/dependencies.json`
records the versions and checksums used for its build.

To install the Release SDK and CLI inside the checkout, run

```sh
make install PREFIX="$PWD/build/sdk"
```

For this local build, the SDK is under `build/sdk` and CMake prepares the
dependency SDKs in the checkout's local cache. On Linux, add their `lib`
directories to `LD_LIBRARY_PATH` if your loader needs them.

### Stream a response with libcai

Save this as `hello.c`. Set `OPENAI_API_KEY` and pass a model ID available to
that API account. Set `CAI_EXAMPLE_ENDPOINT` to use a compatible Responses
endpoint instead of the default.

```c
#include <cai/cai.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
  cai_client_config connection;
  cai_agent_config settings;
  cai_client *client = NULL;
  cai_agent *agent = NULL;
  cai_sink *output = NULL;
  cai_error error;
  int status;

  if (argc != 2) {
    fputs("Usage: ./hello MODEL\n", stderr);
    return 2;
  }
  cai_error_init(&error);
  cai_client_config_init(&connection);
  connection.api_key_env = "OPENAI_API_KEY";
  connection.base_url = getenv("CAI_EXAMPLE_ENDPOINT");
  cai_agent_config_init(&settings);
  settings.model = argv[1];
  settings.disable_auto_compaction = 1;

  status = cai_client_open(&connection, &client, &error);
  if (status == CAI_OK)
    status = client->new_agent(client, &settings, &agent, &error);
  if (status == CAI_OK)
    status = agent->add_user_text(agent, "Say hello in one sentence.", &error);
  if (status == CAI_OK)
    status = cai_sink_stdout(&output, &error);
  if (status == CAI_OK)
    status = agent->stream_text(agent, output, &error);
  if (status == CAI_OK)
    putchar('\n');
  else
    fprintf(stderr, "%s\n",
            error.message ? error.message : cai_status_string(status));

  cai_sink_close(output);
  if (agent != NULL)
    agent->close(agent);
  if (client != NULL)
    client->close(client);
  cai_error_cleanup(&error);
  return status == CAI_OK ? 0 : 1;
}
```

```sh
cc -std=c89 hello.c -o hello $(pkg-config --cflags --libs cai)
./hello YOUR_MODEL_ID
```

### Embed the application in C

Save this as `app.c`. The application accepts ordinary CAI arguments and
uses the default CAI configuration and credential locations. Give an
interactive run exclusive use of its terminal. Run `./cai-host --login`
to set up the default SIWC provider if the app needs credentials.

```c
#include <cai/app.h>
#include <stdio.h>

int main(int argc, char **argv) {
  cai_app_config settings;
  cai_app *app = NULL;
  cai_error error;
  int exit_code = 1;
  int status;

  cai_app_config_init(&settings);
  cai_error_init(&error);
  status = cai_app_open(&settings, &app, &error);
  if (status == CAI_OK)
    status = cai_app_run(app, argc - 1, (const char *const *)(argv + 1),
                         &exit_code, &error);
  if (status != CAI_OK)
    fprintf(stderr, "%s\n",
            error.message ? error.message : cai_status_string(status));
  cai_app_close(app);
  cai_error_cleanup(&error);
  return status == CAI_OK ? exit_code : 1;
}
```

```sh
cc -std=c89 app.c -o cai-host $(pkg-config --cflags --libs cai-app)
./cai-host --help
./cai-host --yes -C /path/to/project
```

For a custom frontend, open the backend with `cai_app_server_open` and
`cai_app_server_start`, wait for readiness, then connect with
`cai_app_client_open`. Drive `cai_app_client_prepare` and
`cai_app_client_pump` from your event loop. The corresponding pkg-config
modules are `cai-app-server` and `cai-app-client`. [Embedding guide](docs/embedding.md#owner-and-custom-frontend)

## Use the SDK from Lua

Use Lua 5.5.1 and LuaRocks. From a checkout, build both native modules
and put them on Lua's module path.

```sh
make lua-runner
cmake --preset debug-lua -DCAI_BUILD_APP=ON -DCAI_BUILD_CONTEXT=ON
cmake --build --preset debug-lua --target cai_lua cai_app_lua
eval "$(luarocks path --tree "$PWD/build/luarocks")"
export LUA_CPATH="$PWD/build/debug-lua/lua/?.so;$LUA_CPATH"
```

Save this as `hello.lua`. It uses the same API key, model and optional
endpoint as the C response example.

```lua
local cai = require("cai")
local model = assert(arg[1], "Usage: hello.lua MODEL")
local client = assert(cai.open({
  api_key = assert(os.getenv("OPENAI_API_KEY"), "Set OPENAI_API_KEY"),
  base_url = os.getenv("CAI_EXAMPLE_ENDPOINT"),
}))
local agent = assert(client:new_agent({
  model = model,
  disable_auto_compaction = 1,
}))
assert(agent:add_user_text("Say hello in one sentence."))
local ok, err = agent:stream({
  response = function(chunk)
    io.write(chunk)
    io.flush()
    return true
  end,
})
agent:close()
client:close()
assert(ok, err and err.message)
io.write("\n")
```

```sh
build/debug-lua/cai_lua_runner hello.lua YOUR_MODEL_ID
```

To embed the application, save this as `app.lua`.

```lua
local application = require("cai.app")
local app = assert(application.open({}))
local code, err = app:run(arg)
app:close()
assert(code, err)
os.exit(code)
```

```sh
build/debug-lua/cai_lua_runner app.lua --help
build/debug-lua/cai_lua_runner app.lua --yes -C /path/to/project
```

## Documentation and source

[Documentation index](docs/README.md) · [C SDK](docs/c-sdk.md) ·
[Lua SDK](docs/lua.md) · [Examples](https://github.com/c89systems/cai/blob/trunk/examples/README.md) · [Development](docs/development.md)

Use the public headers in `include/cai/` for API signatures and ownership
rules. Use `cai --help`, `/help` and `cai --dump-config` for the current
operator interfaces. [MIT license](LICENSE).
