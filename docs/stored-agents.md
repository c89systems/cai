# Stored agents

A stored agent is a named definition with configuration, instructions and
optional bundled tools, skills and resources. It can also hold native
credentials. The bootstrap config seeds `default` on first initialization.
Publication is how later definition changes become available to CAI.
[Configuration](configuration.md)

## Select and publish

Use `--use NAME` at startup or `/use NAME` in the active workspace.
Sessions retain their selected agent. Incompatible provider or continuation
changes can require a new session.

```sh
cai --build agents/engineer
# Edit config.ini and SYSTEM_PROMPT.md in that directory.
cai --make agents/engineer
cai --use engineer -N
```

## Editing lifecycle

`cai --edit-agent NAME` opens editable text in the local editor and publishes
a validated change. Publication checks for a conflicting newer revision.
Reopening preserves uncommented settings, comments, and layout from the last
saved edit. Newly introduced settings are added as commented defaults.
CAI omits saved API keys and native credentials from the edit files. Leave
`api_key` commented to preserve the saved key, set it under `[client]` to
replace the key, or set `api_key = ""` to clear it.
Use `cai --edit-agent NAME --include-credentials` to view and change the saved
values in `CREDENTIALS.ini` and `AUTH.json`. CAI opens these files with mode
0600 and removes the private edit directory when the edit exits. A blank
`AUTH.json` preserves the stored OAuth credentials.
`cai --dump-agent NAME` generates a source copy using the current defaults.
Use `--include-credentials` to include saved credentials in that export.
[Providers](providers.md)

## Instructions and historical export

Session history records the active definition and effective instructions.
Exports use those recorded instructions, so later definition changes do
not alter a past session's attribution. [Sessions](sessions.md#export-and-import)
