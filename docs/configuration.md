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
Application storage defaults to an encrypted Pouch file at `state_dir/pouch`.
The encryption key lives beside it. CAI uses liblockdc guards on the store
file to coordinate session use, deletion, and writers. Close older CAI
instances before upgrading and use the upgraded CAI in every process sharing
the store. On first open, CAI removes the obsolete private lock directory
under exclusive store admission.
[Session journals](journal.md)

Back up a legacy Pouch directory and its key before trying an in-place migration.
Close clients using the directory first. The reissued liblockdc 0.32.0 converts
eligible multifile stores at the same path. Set `disable_migration=true` on the
Pouch endpoint to defer conversion. The withdrawn first 0.32.0 build wrote
an earlier single-file layout. Export any stores created with it using that
build before switching to the reissued SDK.
[Pouch upgrade and recovery](https://github.com/c89systems/liblockdc/blob/v0.32.0/docs/pouch-storage.md#upgrade-a-multifile-root)

## Workspace approval

`cai -y -C DIR` approves the directory and its descendants. The approval is
stored for later runs. `-k` bypasses the gate for one invocation. Approval and
execution policy are independent controls.

## Execution policy

`--yolo` disables CAI's local tool confinement and command environment
filtering. Enabled file tools can use paths outside the workspace with the
host account's permissions. Explicitly disabled tools stay unavailable.
`--no-yolo` selects the default restricted mode. The stored setting is
`[agent] yolo`. In the TUI, `/yolo` shows the current mode and `/yolo on` or
`/yolo off` changes it once active work permits the change.

The managed command runner uses ordinary OS user permissions in both modes.
Restricted mode scopes file tools and working directories and filters command
environments. User-entered shell commands use ordinary user access. Provider
policy diagnostics have their own tool list and use the active file access
policy for those tools. [Tools](tools.md) · [Provider policy diagnostics](providers.md#provider-policy-diagnostics)

## Temporary workspaces and logs

`--temp` gives a run a fresh workspace and private session state. CAI removes
its private state during normal teardown. The cleanup prompt controls whether
the workspace files are also removed. `--temp --force` removes them without
asking.

`/log` points to the active session log when CAI owns it. Native `LOG_*`
settings control logging. Embedders can supply their own logger. [Troubleshooting](troubleshooting.md)
