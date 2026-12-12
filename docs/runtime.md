# Agent runtime and Smith

The core runtime drives agent sessions with queued input, worker execution and
owner-loop events. It exposes cancellation, steering, goals, settings and
subagents. Smith supplies a coding-agent preset with developer instructions and
standard capabilities. [C SDK](c-sdk.md) · [Lua](lua.md)

## Instructions and capabilities

The runtime combines the selected base instructions with approved workspace
instructions and enabled capabilities. Model selection and the stored agent can
change the effective instructions. [Stored agents](stored-agents.md) ·
[Skills](skills.md) · [Tools](tools.md)

Smith uses pinned Codex instructions for recognized models, including their
`openai/` aliases. Other models receive a generic coding prompt adapted from
Codex for CAI. It preserves the configured identity and avoids assuming a model
family. Inspect it as `generic.md` in the output of `cai --dump-system-prompts`.
Explicit developer instructions take precedence.

## Goals and settings

A goal is session state for continuing work across turns. The host or agent can
operate on it through the runtime. Changing model, reasoning or execution
settings occurs at a safe work boundary. [Terminal](terminal.md)

## History, compaction and export APIs

Embedder-provided storage can retain history and runtime state. Compaction
reduces the context sent for future turns. Execution records describe observed
work for history, UI and export. See the public `agent_runtime.h`,
`execution.h` and `handover.h` headers. [Sessions and history](sessions.md)
