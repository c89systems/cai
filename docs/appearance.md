# Terminal appearance

A terminal theme pairs a Softline editor theme with a libmdf Markdown theme.
Use `--theme` at startup, `/theme` at runtime and `--list-themes` to see
available names. The effective application's `NO_COLOR` selects plain prompt
and Markdown styling. A host-supplied raw banner is printed verbatim.

## Notices, warnings, and errors

The terminal uses a timestamped `*` marker for diagnostics and the Web UI uses
a card with the corresponding severity. Provider security interruptions use
the `Security notice` heading. Raw error details are presented as code.
[Provider policy diagnostics](providers.md#provider-policy-diagnostics)

## Prompt, status and timestamps

Submitted terminal prompts use `>` on every row. Slash commands use `$`.
The terminal status line shows the agent name next to the model. The Web UI
shows it in the activity line.
`/status` shows the fuller view and `/log` identifies the session log.
Themes, status fields and timestamp settings are listed in `cai --help` and
the configuration template.
