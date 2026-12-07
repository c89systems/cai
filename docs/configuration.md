# Configuration and storage

## Configuration sources

The bootstrap configuration selects paths, stores and host settings. Its agent
settings seed the initial `default` definition. After publication, the
selected stored agent supplies its own behavior. Explicit flags and embedding
settings can override settings for an invocation. [Stored agents](stored-agents.md)

```sh
cai --dump-config ./defaults.ini
cai --config ./config.ini
cai --home ./agent-home
```

## Paths and named stores

CAI uses XDG locations by default. `--home` groups configuration, state, cache,
data and runtime paths under one root. Explicit path settings take precedence.
Named stores can route sessions, agents, messaging and context separately.
By default, all CAI state shares one encrypted Pouch file at `state_dir/pouch`.
The encryption key lives beside it. CAI uses liblockdc guards on the store
file to coordinate session use, deletion, and writers. Use the upgraded CAI
in every process sharing the store. An optional `[storage] agents_store`
selection routes agent definitions and their login records to another local
encrypted Pouch. Login export and import follow that selection.
[Credential storage](providers.md#credential-storage)

liblockdc handles upgrades from supported Pouch layouts on open. Stop clients
and back up the store with its original key before upgrading. Keep the same
endpoint and key and allow room for a second copy beside the store.
`disable_migration=true` defers migration. [Pouch upgrade and recovery](https://github.com/c89systems/liblockdc/blob/v0.34.0/docs/pouch-storage.md#upgrade-a-v0320-encrypted-container)

## Workspace approval

`cai --yes -C DIR` approves the directory and its descendants. `-f` and
`--force` do the same. The approval is stored for later runs. `-k` bypasses the
gate for one invocation.

## Execution policy

`-y` or `--yolo` disables CAI's local tool confinement and command environment
filtering. Enabled file tools can use paths outside the workspace with the
host account's permissions. Explicitly disabled tools stay unavailable.
`--no-yolo` selects the default restricted mode. The stored setting is
`[agent] yolo`. In the TUI, `/yolo` shows the current mode and `/yolo on` or
`/yolo off` changes it once active work permits the change.

On Linux, restricted managed commands use the system `bwrap` executable
with `--bind-fd` support (Bubblewrap 0.10.0 or a distribution backport).
Install Bubblewrap or set `CAI_BWRAP_PATH` to an absolute executable path
outside the workspace. Startup with the terminal tool enabled requires one
of these or YOLO mode. The sandbox exposes the writable workspace, private
temporary directories, system runtime files and read-only `bin` and `sbin`
directories from the effective `PATH`. `HOME` and `XDG_*` are preserved as
environment variables. User-entered shell commands use ordinary user access.

Managed commands default to a private network namespace. Set
`[terminal] allow_network = true` or start CAI with `--terminal-network full`
to let them use host networking, including host localhost, inside the
filesystem and process sandbox. `--terminal-network off` overrides the
configured setting. Set this policy when starting the workspace owner and
check the effective mode with `/status`. YOLO always uses host networking.
In C, set `cai_terminal_tool_config.allow_network`. Lua Smith constructors
accept `terminal_allow_network = true`. Provider requests use CAI's own
network connection.

Provider policy diagnostics use the active file access policy for their tools.
[Tools](tools.md) · [Provider policy diagnostics](providers.md#provider-policy-diagnostics)

## Temporary workspaces and logs

`--temp` gives a run a fresh workspace and private session state. CAI removes
its private state during normal teardown. The cleanup prompt controls whether
the workspace files are also removed. `--temp --force` removes them without
asking.

`/log` points to the active session log when CAI owns it. Native `LOG_*`
settings control logging. Embedders can supply their own logger. [Troubleshooting](troubleshooting.md)
