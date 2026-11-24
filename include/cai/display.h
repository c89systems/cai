/** @file cai/display.h
 * Sink-based presentation of agent tool activity and submitted
 * patches. This module has no softline or libmdf dependency.
 */
#ifndef CAI_DISPLAY_H
#define CAI_DISPLAY_H
#include <cai/agent_runtime.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct cai_tool_display cai_tool_display;
typedef enum cai_tool_output_mode {
  CAI_TOOL_OUTPUT_COMPACT = 0,
  CAI_TOOL_OUTPUT_FULL = 1
} cai_tool_output_mode;
typedef struct cai_tool_display_config {
  /** Borrowed output sink. The renderer never closes it. */
  cai_sink *sink;
  /** Enable patch backgrounds and gray/green/red activity markers. Activity
   * verbs use normal cyan and labels bold bright cyan until set_palette.
   * Command output retains recognized ANSI SGR colors/styles only when enabled.
   */
  int color;
  /** Default captured by the next tool call; compact is the zero default. */
  int mode;
  /** Command preview line count; zero selects five. */
  size_t preview_lines;
  /** Optional host callback before each activity heading. Ensure a blank row
   * after any preceding feed output; return a CAI status. Context is borrowed.
   * Without it the renderer separates its own activity blocks. */
  int (*begin_block)(void *context, cai_error *error);
  void *begin_block_context;
  /** Prefix headings with original event DTGs. Zero timestamps stay absent.
   * Tool headings prefer the originating call's start time. A later
   * failure notice uses the timestamp of the reported outcome.
   * utc selects Zulu; otherwise use host local time, including historical DST.
   * Color-enabled timestamps use normal gray independently of the palette. */
  int timestamps;
  int utc;
} cai_tool_display_config;

/** Create an owner-thread renderer. No sink ownership is transferred.
 * Finish events release call state; close releases any remaining active calls.
 * The renderer does not synchronize concurrent calls.
 */
int cai_tool_display_new(const cai_tool_display_config *config,
                         cai_tool_display **out, cai_error *error);
typedef enum cai_tool_diff_kind {
  CAI_TOOL_DIFF_HEADER = 1,
  CAI_TOOL_DIFF_CONTEXT,
  CAI_TOOL_DIFF_ADDED,
  CAI_TOOL_DIFF_REMOVED
} cai_tool_diff_kind;

typedef enum cai_tool_section_body {
  CAI_TOOL_SECTION_MARKDOWN = 0,
  CAI_TOOL_SECTION_DIFF,
  CAI_TOOL_SECTION_TEXT
} cai_tool_section_body;

/** Optional output for frontends that render their own headings and diff
 * rows. Callbacks borrow UTF-8 for the call and return a CAI status. Heading
 * text contains the verb, bounded label and any duration. Result is negative
 * for activity, zero for failure, positive for success. Body is a
 * cai_tool_section_body value describing the output beneath the heading.
 * Diff chunks can span calls and change kind at LF boundaries. The normal
 * sink continues to receive plain output. Set before consuming events.
 * The display copies the callbacks and borrows their context. */
typedef struct cai_tool_display_sections {
  void *context;
  int (*heading)(void *context, const char *verb, const char *label, int result,
                 int body, unsigned long long timestamp_ns, cai_error *error);
  int (*diff)(void *context, cai_tool_diff_kind kind, const char *data,
              size_t length, cai_error *error);
} cai_tool_display_sections;

int cai_tool_display_set_sections(cai_tool_display *display,
                                  const cai_tool_display_sections *sections,
                                  cai_error *error);
/** Select the mode for future calls. Active calls keep their captured mode. */
int cai_tool_display_set_mode(cai_tool_display *display, int mode,
                              cai_error *error);
/** Enable/disable colors between events without replacing active calls.
 * Future output uses the new setting; command identity, preview limits and
 * split UTF-8/control decoding state are retained. enabled must be 0 or 1. */
int cai_tool_display_set_color(cai_tool_display *display, int enabled,
                               cai_error *error);
/** Copy activity and label foregrounds between owner-thread events, without
 * losing active calls or split output decoding. Do not call from the sink.
 * Each is empty (terminal default), or
 * one foreground-only SGR, at most 31 bytes: 30..37/90..97/39, 38;5;N or
 * 38;2;R;G;B, with components 0..255. Invalid input leaves both unchanged.
 * Activity/durations use normal weight; labels use bold. Marker and diff colors
 * are independent. Color-off suppresses every style. Strings are borrowed only
 * for this call. This API does not depend on a theme or Markdown library. */
int cai_tool_display_set_palette(cai_tool_display *display,
                                 const char *activity_foreground,
                                 const char *label_foreground,
                                 cai_error *error);
/** Advance delayed command headings on the owner thread at a feed boundary.
 * Reuse the host UI timer; no thread or timer is created by this renderer.
 * A live command shows Running once after two monotonic seconds or before its
 * first nonempty output event, whichever comes first. A command completed
 * before either shows its outcome heading, followed by any final output.
 * Replayed commands never acquire a Running heading. Sink/clock errors return
 * normally. Do not call from the sink or in the middle of another document. */
int cai_tool_display_tick(cai_tool_display *display, cai_error *error);
/** Whether a live command still needs a delayed heading. Owner-thread query;
 * returns zero for NULL, completed commands and replay. Keep the host timer
 * active while true, even if the model's turn has already ended. */
int cai_tool_display_needs_tick(const cai_tool_display *display);
/** Set terminal columns for numbered, wrapped patch rows (32..4096).
 * Zero selects the default unwrapped patch format. Colored changed rows fill
 * the specified width; continuations align below the content. Width changes
 * apply at the next logical patch row, including during an active tool call.
 * Uses the host's LC_CTYPE for Unicode cell widths. No terminal I/O is queried.
 * Native runtime location events provide real file numbers; unavailable
 * positions leave a blank gutter. Sources/sinks remain borrowed.
 */
int cai_tool_display_set_width(cai_tool_display *display, size_t width,
                               cai_error *error);
/** Consume a borrowed owner-thread runtime event. Payloads are written as they
 * arrive; command output is never retained for later expansion. Sink failures
 * propagate to the caller. Review/subagent tool starts have immediate activity
 * receipts; manual review events print start/finish markers.
 * Command previews filter terminal controls, retain
 * recognized SGR colors/styles when color is enabled, and reset styling before
 * returning. Split controls/UTF-8 and styles are tracked per command. CRLF is
 * normalized; standalone CR starts a new transcript line. Incomplete controls
 * are discarded. Malformed UTF-8 and non-control binary bytes are escaped;
 * other tool labels, results and patch contents continue to escape control
 * bytes literally. Successful headings use terminal_duration_ms, in
 * milliseconds below one second and whole seconds otherwise. Failed command
 * headings report the available exit code or signal. Replay reports a failure
 * discovered after the heading as a separate notice naming its command.
 * REASONING_TOOL_RESULT presents the outcome without altering the model's
 * tool result.
 */
int cai_tool_display_event(cai_tool_display *display,
                           const cai_agent_runtime_event *event,
                           cai_error *error);
/** Present a host-formatted tool completion instead of its raw result.
 * event must be a completed/failed tool event. verb and label are plain text,
 * escaped by the renderer; success selects the marker color. Releases the
 * originating display call just like normal completion. Hosts can then render
 * structured details through their own Markdown renderer. The original event
 * and model-visible tool result are never modified. */
int cai_tool_display_summary(cai_tool_display *display,
                             const cai_agent_runtime_event *event,
                             const char *verb, const char *label, int success,
                             cai_error *error);
/** Duration unavailable when opening a saved command receipt. */
#define CAI_TOOL_DURATION_UNKNOWN ((unsigned long long)-1)

/** Begin a saved completion with its final heading before streaming its body.
 * Unlike summary(), retains per-call preview/control state. Follow with
 * TERMINAL_OUTPUT events and a TERMINAL_COMMAND_COMPLETED event (empty data)
 * to flush and release it, without another heading. The completion's terminal
 * status is used by that final event for command failures. No output is saved
 * or executed. A "Ran" verb includes event->terminal_duration_ms in the
 * heading unless it is CAI_TOOL_DURATION_UNKNOWN. Labels follow summary()
 * semantics. A negative success value indicates that the exit status is
 * unavailable when the heading opens. */
int cai_tool_display_replay_begin(cai_tool_display *display,
                                  const cai_agent_runtime_event *event,
                                  const char *verb, const char *label,
                                  int success, cai_error *error);
/** Begin observing a live command through saved/remote results when its
 * final status is unavailable. The normal live Running heading precedes
 * output. Complete the display with the actual terminal completion event.
 * Retains only the copied label and bounded preview/control state. */
int cai_tool_display_saved_begin(cai_tool_display *,
                                 const cai_agent_runtime_event *,
                                 const char *label, cai_error *);
/** Release the renderer and retained state. NULL is accepted; the sink is
 * left open. Do not call from its sink callback.
 */
void cai_tool_display_close(cai_tool_display *display);
/** Render a submitted Codex apply_patch body directly from a source to a sink.
 * No files or VCS state are read. Full mode preserves all supplied context;
 * compact mode retains one surrounding line and collapses interior context
 * with a vertical ellipsis. A bounded line buffer is used; long changed lines
 * flow in chunks, while exceptionally long compact context is visibly clipped.
 * Sources and sinks remain caller-owned. Input need not be rewindable.
 */
int cai_patch_render(cai_source *patch, const cai_tool_display_config *config,
                     cai_error *error);
/** Direct patch rendering with explicit terminal columns; zero is unwrapped.
 * Add-file rows start at one. Updates can use numeric "@@ -OLD +NEW @@"
 * headers; bare/context-anchor headers leave the gutter blank because the
 * source alone cannot identify matched file positions. No files are read.
 */
int cai_patch_render_width(cai_source *patch,
                           const cai_tool_display_config *config, size_t width,
                           cai_error *error);
#ifdef __cplusplus
}
#endif
#endif
