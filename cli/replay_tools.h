#ifndef CAI_CLI_REPLAY_TOOLS_H
#define CAI_CLI_REPLAY_TOOLS_H
#include <cai/display.h>
#include <cai/execution.h>
#include <cai/transcript.h>

typedef struct cai_cli_replay_tools cai_cli_replay_tools;
/** Merge an ephemeral tool-output range into the same bounded command display.
 * Completed results skip only bytes already displayed; replay needs no live
 * history/cache. Unknown origins and noncontiguous spans wait for saved output.
 */
int cai_cli_replay_tools_live(cai_cli_replay_tools *,
                              const cai_transcript_event *, cai_tool_display *,
                              cai_error *);
/** This record can write subprocess bytes directly to the output sink.
 * Finish a preceding Markdown document before following it; other tool-body
 * chunks retain their parser until a semantic boundary or display receipt. */
int cai_cli_replay_tools_command_output(const cai_execution_record *);
/** Decode saved runner results into command start, output and exit events for
 * the workspace Commands view. One decoder belongs to one restoration pass. */
int cai_cli_replay_tools_commands(cai_cli_replay_tools **,
                                  const cai_execution_record *,
                                  cai_agent_runtime_event_fn, void *,
                                  cai_error *);
/* Index only bounded labels/status, never tool output. Older selected turns
 * can be evicted while the normal recovery/index pass advances. */
int cai_cli_replay_tools_index(cai_cli_replay_tools **tools,
                               const cai_execution_record *record,
                               unsigned long long sequence,
                               unsigned long long first, cai_error *error);
/* Returns handled=0 for non-tool execution records. Saved bodies are decoded
 * incrementally on the owner thread and use the live display's preview limit.
 * An optional busy_details hook joins that receipt's Markdown to its heading.
 */
int cai_cli_replay_tools_render(cai_cli_replay_tools *tools,
                                const cai_execution_record *record,
                                cai_tool_display *display, int mode,
                                size_t width,
                                int (*markdown)(void *, const char *, size_t),
                                void (*busy_details)(void *), void *context,
                                int *handled, cai_error *error);
/* Flush any command whose recorded tail was interrupted. */
int cai_cli_replay_tools_finish(cai_cli_replay_tools *tools, cai_error *error);
/** One-pass remote presentation: consume ordered decoded execution chunks
 * directly, without a history index scan or retaining output. Replayed
 * commands show their heading before their first output.
 * Do not mix this receiver with the two-pass index/render receiver. */
int cai_cli_replay_tools_follow(cai_cli_replay_tools **,
                                const cai_execution_record *,
                                cai_tool_display *, int replay, int mode,
                                size_t width,
                                int (*markdown)(void *, const char *, size_t),
                                void (*busy_details)(void *), void *,
                                int *handled, cai_error *);
void cai_cli_replay_tools_close(cai_cli_replay_tools *tools);
/** Identity of the originating command during follow/live display callbacks.
 * The same value covers exec, write_stdin and live output. Zero means no
 * command. */
uint64_t cai_cli_replay_tools_presenting_command(const cai_cli_replay_tools *);
#endif
