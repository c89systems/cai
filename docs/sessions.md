# Sessions, history and exports

A session records an interaction and can be reopened by its ID. Running `cai`
normally resumes the latest session for the workspace. Use `cai -N` for a
fresh session, `cai -R` to list resumable sessions, and `cai --resume ID` to
select one explicitly. The terminal also offers `/new` and `/resume`.

## Replay and prompt recall

Replay displays saved activity. Prompt recall gives the editor access to
earlier user input and saved drafts. The model receives the session's
continuation context, which is a separate projection. [Session journals](journal.md)

## Retention, trim and compaction

Retention controls how long inactive sessions remain. Use the listing and
deletion options from `cai --help` to manage saved sessions. `/trim` removes
selected recent history, and `/compact` reduces model context within the
session. Use `/help` for the current forms.

## Export and import

`cai --export ID` writes session artifacts for handoff and inspection.
Markdown is the readable view. JSONL retains native records and can be
imported with `cai --import FILE`. The export uses the session's saved
instructions and execution history. [Native export](workspace-export.md)
