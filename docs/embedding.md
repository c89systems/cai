# Embedding the application

Use `libcai` directly to control inference and agent state in your own process.
Use the application libraries when you want CAI's workspace, stored agents,
authentication and session lifecycle. [C SDK](c-sdk.md) · [Runnable C and Lua examples](../README.md)

| Library | Header | pkg-config module | Responsibility |
| --- | --- | --- | --- |
| `libcai_app` | `cai/app.h` | `cai-app` | Interactive terminal, batch and maintenance entry points |
| `libcai_app_server` | `cai/app_server.h` | `cai-app-server` | Workspace owner, runtime, queues and storage |
| `libcai_app_client` | `cai/app_client.h` | `cai-app-client` | Typed connection to an existing owner |

## Application facade

Initialize `cai_app_config` and pass arguments without the executable name.
The host can supply paths, overrides, a logger, startup text and native tools.
Interactive invocations need exclusive use of the terminal. Batch invocation
submits input through the ordinary workspace queue. Help, login, publication,
listing and offline export use the maintenance path without starting inference.
[Configuration](configuration.md) · [Storing credentials](providers.md#credential-storage)

## Owner and custom frontend

Open and start the server with per-instance settings. Wait until it is ready,
then attach the client and drive `prepare` and `pump` from your event loop.
The client receives typed receipts and events. Your host owns draft editing
and display. Use STOP and join to settle the owner lifecycle. The public
headers define ownership, callback lifetimes and threading.
[Workspace ownership](workspace-server.md)

Standalone builds can select `CAI_BUILD_APP_SERVER` or `CAI_BUILD_APP_CLIENT`
and disable `CAI_BUILD_APP` and `CAI_BUILD_CLI`. Install the corresponding SDK
component with the core library. The Lua facades expose the same owner,
client and application roles. [Lua SDK](lua.md) · [Supported builds](development.md)
