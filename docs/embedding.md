# Embedding the CAI application

Use `libcai_app` to run the application in a host process. Use the standalone
server SDK when the host owns a backend and provides its own interface. Use
the client SDK when an owner already exists. [Server](application-server.md) ·
[Client](application-client.md)

## Synchronous application receiver

Include `cai/app.h` and initialize a `cai_app_config` before opening the
receiver. Pass arguments without the program name. Interactive runs use the
host's terminal and compose a workspace owner with a socket frontend. Batch
runs and [maintenance utilities](application-utilities.md) also use the
application receiver. Give an interactive run exclusive use of its terminal.

The host can set application identity, paths, configuration overrides, a
logger, and optional startup text. The receiver captures the directory and
environment for its own use. Settings and arguments are per instance.
[Configuration](configuration.md)

## Observing and controlling a run

Embedding hosts can observe status and submit controls through the app or
owner API. Callbacks run in the context specified by the public interface.
Use asynchronous start, STOP and join for a controller that must coexist
with another event loop. The public headers define ownership, threading and
callback rules.

For native tools, register the host's tools through the configuration callback.
For loadable tools, use the [plugin interface](plugins.md). See [Lua](lua.md)
for the corresponding binding, and [examples](https://github.com/c89systems/cai/blob/trunk/examples/README.md) for host programs.

## Shared services

[Messaging](agent-messaging.md) exchanges input between sessions.
[Kanban](kanban.md) can be embedded separately from the terminal.
[Context](context.md) provides shared documents and attachments.

## Darwin port assessment

Darwin SDK compilation and runtime verification are separate. See the
[development guide](development.md) for target and release workflows.
