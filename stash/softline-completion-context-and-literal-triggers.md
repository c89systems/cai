# Softline completion activation needs a host-context veto

Originally reproduced with Softline 0.16.0 on x86-64 musl and glibc Debug.
The 0.18.0 release still removes the trigger in `sl_completion_finish()`
based on activation and `strip_trigger`, regardless of matching or acceptance.
The public native provider struct still has no context predicate.
The browser already has a literal-input path, but `CompletionModel.finish()`
in `web/completion.js` strips an activated trigger without checking whether
the token matched. Matching and acceptance should have the same semantics
in both editors.

CAI registers `$` skill and `@` filename providers with `SL_COMPLETION_WORD`
and `strip_trigger = 1`, as required for prompt completion. Shell input uses
`!COMMAND` in the same editor, and must preserve its literal bytes.

## Reproduction and evidence

1. Enable those prompt providers.
2. Type `!kill -TERM $$` and press Enter, without selecting a completion.
3. The submitted command is `!kill -TERM $` and `/bin/sh` reports
   `kill: Illegal number: $`, exiting 2 instead of terminating itself.

CAI's `tests/cli_shell_test.sh` reproduces this at its explicit shell-exit-143
assertion. Logs in this checkout:

- `build/workspace-path-focused-tests.log` (changed native code)
- `build/workspace-path-baseline-shell.log` (preceding musl fixture)

The command_input journal event itself contains the single `$`; this is not a
renderer artifact. The completion callback never emits a shell command.

The installed public documentation says strip_trigger applies on normal exit
or submission. Upstream `src/softline.c`, `sl_completion_finish`, removes an
active provider's trigger unconditionally, including when the token has no
matching candidates or no candidate was accepted. `sl_completion_prepare`
activates WORD providers solely by token position, including inside `!` shell
input. Returning no candidates does not decline activation. Returning an error
disables stripping but also sets an editor error and rings the bell, so it is
not a suitable ordinary context veto.

## Requested API and semantics

Add an optional provider activation predicate, evaluated on the input owner
before activation, snapshots or stripping. The host can inspect the draft and
cursor through public APIs and decline completions in shell input or another
literal context. Declining must preserve all text, produce no bell/error, and
leave ordinary editing, queueing and steering behavior unchanged. It must not
be a failed-provider result or require per-keystroke provider reinstallation.

Preserve unmatched literal triggers on exit and submission, including `$5`,
`$$`, and an unmatched `@` token. Strip the prefix when the user accepts a
candidate or types an exact candidate, including directory continuations.
If the user edits an accepted token into an unmatched value, preserve the
trigger on exit. Keep the decision in Softline's editor and undo model.

CAI would use the predicate to disable its prompt-only `$`/`@` providers for
`!` commands. It should not guess how to reconstruct already stripped text.

## Verification requested

Cover literal shell PID and environment variables, `@` text, empty results,
a visible ghost that was never accepted, and a candidate edited into an
unmatched token. Also exercise exact typed matches, Tab and Right/Ctrl-F
acceptance, directory continuation, undo, simulated typing, paste/yank,
queued or steered submission, and editing a queued shell command. A veto
must leave the text intact without invoking the provider, ringing the bell,
or replacing the editor state. Verify the equivalent behavior in the browser
using the completion-provider events it already consumes.
