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

The optional [CAI agent authoring skill](../examples/skills/cai-agent-authoring/SKILL.md)
uses the same package commands.

## Editing lifecycle

`cai --edit-agent NAME` opens editable text in the local editor and publishes
a validated change. CAI saves one private patch against the generated agent
defaults. Reopening, dumping, and activating the agent apply that patch to
the current defaults. Edits preserve explicit settings, comments, and
layout. New settings appear with their current defaults. If a
patch hunk can no longer be placed safely, `--edit-agent` marks it for
resolution. Publication also checks for a conflicting newer agent revision.

Ordinary edits and dumps mask API keys and MCP OAuth client credentials,
including values in commented assignments. An untouched masked line keeps
its saved value. Set an explicit replacement to change it from the masked
view. Use `--include-credentials` to see and edit the full lines in
`config.ini`. Commenting out a visible assignment keeps that exact line and
disables the assignment. Deleting the line removes it from the configuration.
CAI opens the file with mode `0600` and removes the private edit directory
after completion or cancellation. The view exposes provider API keys, MCP
bearer keys, and MCP machine-to-machine client IDs and secrets. SIWC and
Codex-compatible login tokens are opaque Pouch records, separate from the
agent configuration and its patch. [Credential storage](providers.md#credential-storage)

## Instructions and historical export

Session history records the active definition and effective instructions.
Exports use those recorded instructions, so later definition changes do
not alter a past session's attribution. [Sessions](sessions.md#export-and-import)
