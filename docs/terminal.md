# Using the CAI terminal and browser

Run `cai` in an approved project directory. The terminal uses Softline editing
and libmdf presentation. `cai --web` enables the browser frontend.
`cai --headless --web` serves it from a headless owner. Both frontends attach to
the workspace owner. [Workspace ownership](workspace-server.md)

## Commands to start with

| Command | Use |
| --- | --- |
| `/help`, `/status`, `/log` | Find commands, inspect active state and locate the log. |
| `/new`, `/resume`, `/export` | Manage sessions and exports. |
| `/model`, `/reasoning`, `/tier list` | Inspect model, reasoning and routing options. |
| `/provider [NAME]`, `/p` | Show the current provider or confirm a change for this session. |
| `/tools`, `/mcp`, `/skills` | Inspect available capabilities. |
| `/goal`, `/review`, `/review_and_fix` | Inspect a goal, run a review, or start review-and-fix pursuit. |
| `/theme`, `/output` | Adjust terminal presentation. |

`cai -l` and `/resume` show when each session was last saved as a date-time
group (DTG). Use `--utc` for UTC timestamps.

## Input and queue

Enter submits ordinary input. Alt-Enter can steer active work at a response
boundary. The terminal shows queued input and supports editing it with Alt-E.
Escape stops active work and pauses an active goal. Alt-Q saves an unsent
draft before detaching when prompt recall is available. [Queue ownership](workspace-server.md#input-and-command-lifecycle)

`/revert_last` stops an active turn and removes the newest editable prompt
and its turn from session history. The original prompt returns to the editor
that issued the command. Submit the draft to run it ahead of later queued
prompts. Clearing the draft leaves the queue paused. Files and other actions
already changed by tools stay as they are.

## Shell commands and handoff

Use `!COMMAND` for a user-entered command or `/shell` to hand the terminal to a
shell. `/shell_context` controls sharing for pipe commands.
`/browser_shell` shows the browser shell setting, and `/browser_shell on` or
`/browser_shell off` changes it. [Execution policy](configuration.md#execution-policy)

## Batch input and workspace lifetime

`cai -n -i 'Summarize this project'` submits batch input and writes the final
answer to stdout. A workspace can also be controlled by an existing owner
through a batch attachment. `/quit` detaches and lets accepted work drain
where appropriate. `/quit now` requests immediate exit. A persistent owner
can survive its attachments. [Workspace ownership](workspace-server.md)
