#include "../cli/replay_tools.h"
#include <assert.h>
#include <cai/dtg.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct fixture {
  cai_cli_replay_tools *tools;
  cai_tool_display *display;
  cai_sink *sink;
  cai_error error;
  char text[32768];
  size_t length;
  unsigned long long sequence, timestamp_ns;
  int fail, phase, mode, replay;
} fixture;
static int capture(void *context, const void *bytes, size_t count,
                   cai_error *error) {
  fixture *f = context;
  (void)error;
  if (f->fail)
    return CAI_ERR_TRANSPORT;
  assert(count < sizeof(f->text) - f->length);
  memcpy(f->text + f->length, bytes, count);
  f->length += count;
  f->text[f->length] = '\0';
  return CAI_OK;
}
static int markdown(void *context, const char *bytes, size_t count) {
  return capture(context, bytes, count, NULL) == CAI_OK ? 0 : -1;
}
static int capture_command(void *context, const cai_agent_runtime_event *event,
                           cai_error *error) {
  char status[64];
  int length;
  switch (event->type) {
  case CAI_AGENT_EVENT_TERMINAL_COMMAND_STARTED:
    capture(context, "$ ", 2U, error);
    capture(context, event->data, event->data_length, error);
    return capture(context, "\n", 1U, error);
  case CAI_AGENT_EVENT_TERMINAL_OUTPUT:
    return capture(context, event->data, event->data_length, error);
  case CAI_AGENT_EVENT_TERMINAL_COMMAND_COMPLETED:
    length = event->terminal_has_signal
                 ? snprintf(status, sizeof(status), "[signal %lld]\n",
                            event->terminal_signal)
                 : snprintf(status, sizeof(status), "[exit %lld]\n",
                            event->terminal_exit_code);
    return capture(context, status, (size_t)length, error);
  default:
    assert(0);
    return CAI_ERR_INVALID;
  }
}
static void open_fixture(fixture *f, int full) {
  cai_sink_callbacks sink;
  cai_tool_display_config config;
  memset(f, 0, sizeof(*f));
  cai_error_init(&f->error);
  memset(&sink, 0, sizeof(sink));
  sink.context = f;
  sink.write = capture;
  assert(cai_sink_from_callbacks(&sink, &f->sink, &f->error) == CAI_OK);
  memset(&config, 0, sizeof(config));
  config.sink = f->sink;
  config.mode = full ? CAI_TOOL_OUTPUT_FULL : CAI_TOOL_OUTPUT_COMPACT;
  config.timestamps = config.utc = 1;
  f->mode = config.mode;
  assert(cai_tool_display_new(&config, &f->display, &f->error) == CAI_OK);
  assert(cai_tool_display_set_width(f->display, 80U, &f->error) == CAI_OK);
}
static void close_fixture(fixture *f) {
  cai_cli_replay_tools_close(f->tools);
  cai_tool_display_close(f->display);
  cai_sink_close(f->sink);
  cai_error_cleanup(&f->error);
}
static int record(fixture *f, const char *session, const char *id,
                  const char *name, const char *kind, const char *field,
                  const char *data, size_t step) {
  cai_execution_record r;
  size_t count = strlen(data), offset = 0U, n;
  int handled, rc;
  do {
    memset(&r, 0, sizeof(r));
    r.session_id = session;
    r.call_id = id;
    r.tool_name = name;
    r.kind = kind;
    r.field = field;
    r.offset = offset;
    r.timestamp_ns = f->timestamp_ns;
    n = count - offset;
    if (n > step)
      n = step;
    assert(n <= CAI_EXECUTION_CHUNK_BYTES);
    memcpy(r.data, data + offset, n);
    r.data[n] = '\0';
    offset += n;
    r.final = offset == count;
    if (!f->phase)
      rc = cai_cli_replay_tools_index(&f->tools, &r, ++f->sequence, 1U,
                                      &f->error);
    else if (f->phase == 2) {
      rc = cai_cli_replay_tools_follow(&f->tools, &r, f->display, f->replay,
                                       f->mode, 72U, markdown, NULL, f,
                                       &handled, &f->error);
      assert(handled);
    } else if (f->phase == 3) {
      rc = cai_cli_replay_tools_commands(&f->tools, &r, capture_command, f,
                                         &f->error);
    } else {
      rc = cai_cli_replay_tools_render(f->tools, &r, f->display, f->mode, 72U,
                                       markdown, NULL, f, &handled, &f->error);
      assert(handled);
    }
    if (rc != CAI_OK)
      return rc;
  } while (offset < count);
  return CAI_OK;
}
#define FEED(s, id, tool, kind, field, data, step)                             \
  assert(record(&f, s, id, tool, kind, field, data, step) == CAI_OK)
static void workspace_commands(void) {
  fixture *f = calloc(1U, sizeof(*f));
  assert(f != NULL);
  f->phase = 3;
  cai_error_init(&f->error);
  assert(record(f, "parent", "exec", "exec_command", "tool.arguments", "data",
                "{\"cmd\":\"run pipes\"}", 1U) == CAI_OK);
  assert(record(f, "parent", "exec", "exec_command", "tool.output", "data",
                "{\"session_id\":\"terminal-1\",\"command_id\":2,"
                "\"output_offset\":0,\"output\":\"one\\n\"}",
                1U) == CAI_OK);
  assert(record(f, "parent", "busy", "exec_command", "tool.output", "data",
                "{\"accepted\":false,\"session_id\":\"terminal-1\","
                "\"command_id\":2,\"output\":\"ignored\"}",
                1U) == CAI_OK);
  assert(record(f, "child", "exec", "exec_command", "tool.arguments", "data",
                "{\"cmd\":\"child command\"}", 1U) == CAI_OK);
  assert(record(f, "child", "exec", "exec_command", "tool.output", "data",
                "{\"session_id\":\"terminal-1\",\"command_id\":2,"
                "\"exit_code\":0,\"signal\":0,\"output\":\"\"}",
                1U) == CAI_OK);
  assert(record(f, "parent", "poll", "write_stdin", "tool.output", "data",
                "{\"session_id\":\"terminal-1\",\"command_id\":2,"
                "\"signal\":2,\"output_offset\":0,"
                "\"output\":\"one\\n\\u03bb\\n\"}",
                1U) == CAI_OK);
  assert(strcmp(f->text, "$ run pipes\none\n$ child command\n[exit 0]\n"
                         "λ\n[signal 2]\n") == 0);
  close_fixture(f);
  free(f);
}

static void commands(int full, size_t step) {
  fixture f;
  int phase;
  const char *body =
      "{\"output\":\"one\\ntwo\\nthree\\nfour\\nfive\\nsix\\n\\u03bb\\n\","
      "\"session_id\":\"terminal-1\",\"running\":true}";
  open_fixture(&f, full);
  for (phase = 0; phase < 2; phase++) {
    f.phase = phase;
    FEED("parent", "a", "exec_command", "tool.started", NULL, "", step);
    FEED("parent", "a", "exec_command", "tool.arguments", "data",
         "{\"cmd\":\"printf 'hello'\"}", step);
    FEED("parent", "a", "exec_command", "tool.completed", NULL, "", step);
    FEED("parent", "a", "exec_command", "tool.output", "data", body, step);
    FEED("parent", "busy", "exec_command", "tool.arguments", "data",
         "{\"cmd\":\"must not run\"}", step);
    FEED("parent", "busy", "exec_command", "tool.completed", NULL, "", step);
    FEED(
        "parent", "busy", "exec_command", "tool.output", "data",
        "{\"status\":\"busy\",\"accepted\":false,\"session_id\":\"terminal-1\","
        "\"command_id\":1,\"active_command\":\"printf "
        "'hello'\",\"output\":\"\"}",
        step);
    /* write_stdin recovers the originating command, even with a distinct
     * tool call ID. A child's identical call/terminal IDs cannot replace it. */
    FEED("child", "a", "exec_command", "tool.arguments", "data",
         "{\"cmd\":\"child command\"}", step);
    FEED("child", "a", "exec_command", "tool.completed", NULL, "", step);
    FEED("child", "a", "exec_command", "tool.output", "data",
         "{\"session_id\":\"terminal-1\",\"output\":\"\\u001b[32mchild\\u001b["
         "0m\\n\\u001b]0;hidden\\u0007\",\"exit_code\":0}",
         step);
    FEED("parent", "b", "write_stdin", "tool.arguments", "data",
         "{\"session_id\":\"terminal-1\"}", step);
    FEED("parent", "b", "write_stdin", "tool.completed", NULL, "", step);
    FEED("parent", "b", "write_stdin", "tool.output", "data",
         "{\"session_id\":\"terminal-1\",\"output\":\"later\\n\",\"exit_code\":"
         "7,\"signal\":0,\"duration_ms\":63000}",
         step);
  }
  assert(strstr(
      f.text,
      "* Failed printf 'hello' (exit 7)\none\ntwo\nthree\nfour\nfive\n"));
  assert(strstr(f.text, "* Ran child command (0ms)\nchild\n"));
  assert(strstr(strstr(f.text, "* Failed printf 'hello' (exit 7)") + 1,
                "* Failed printf 'hello' (exit 7)") == NULL);
  assert(!strstr(f.text, "Running"));
  assert(!strstr(f.text, "Tool completed"));
  assert(!strstr(f.text, "session_id"));
  assert(strstr(f.text, "* Busy command not started\n"));
  assert(strstr(f.text, "Active handle: `terminal-1`"));
  assert(!strstr(f.text, "\"accepted\""));
  assert(!strstr(f.text, "hidden"));
  assert(!strchr(f.text, '\033'));
  if (full) {
    assert(strstr(f.text, "six\nλ\n"));
    assert(strstr(f.text, "later\n"));
    assert(!strstr(f.text, "omitted"));
  } else {
    assert(!strstr(f.text, "six\n"));
    assert(strstr(f.text, "output omitted"));
  }
  close_fixture(&f);
}
static void native_tools(void) {
  fixture f;
  int phase;
  open_fixture(&f, 0);
  for (phase = 0; phase < 2; phase++) {
    f.phase = phase;
    FEED("s", "read", "read_file", "tool.arguments", "data",
         "{\"path\":\"src/main.c\"}", 2U);
    FEED("s", "read", "read_file", "tool.completed", NULL, "", 2U);
    FEED("s", "read", "read_file", "tool.output", "data",
         "private file content", 2U);
    FEED("s", "reason", "set_reasoning", "tool.completed", NULL, "", 10U);
    FEED("s", "reason", "set_reasoning", "tool.output", "data", "ok", 10U);
    FEED("s", "reason", "set_reasoning", "reasoning.receipt", NULL,
         "requested high (high): medium -> high", 4096U);
    FEED("s", "patch", "apply_patch", "tool.arguments", "data",
         "*** Begin Patch\n*** Update File: x.c\n@@\n-old\n+new\n*** End "
         "Patch\n",
         7U);
    FEED("s", "patch", "apply_patch", "tool.completed", NULL, "", 10U);
    FEED("s", "patch", "apply_patch", "tool.output", "data",
         "Success. Updated the following files:\nM x.c\n", 10U);
    FEED("s", "patch", "apply_patch", "tool.patch_locations", "data", "20 20\n",
         2U);
    FEED("s", "patch", "apply_patch", "tool.patch", "data",
         "*** Begin Patch\n*** Update File: x.c\n@@\n context\n-old\n+new\n "
         "after\n*** End Patch\n",
         2U);
    FEED("s", "bad", "apply_patch", "tool.failed", NULL, "", 10U);
    FEED("s", "bad", "apply_patch", "tool.failed", "message",
         "Patch does not match.", 100U);
    FEED("s", "hosted", "web_search_call", "hosted.tool", "item",
         "{\"id\":\"hosted\"}", 2U);
    FEED("s", "partial", "exec_command", "tool.arguments", "data",
         "{\"cmd\":\"interrupted command\"}", 2U);
    FEED("s", "partial", "exec_command", "tool.failed", "message",
         "command interrupted", 2U);
    FEED("s", "partial", "exec_command", "tool.partial_output", "data",
         "{\"output\":\"partial command text\\n\"}", 2U);
    FEED("s", "original", "apply_patch", "tool.arguments", "data",
         "*** Begin Patch\n*** Update File: "
         "original.c\n@@\n-old\n+retained\n*** End Patch\n",
         7U);
    FEED("s", "original", "apply_patch", "tool.completed", NULL, "", 10U);
    FEED("s", "original", "apply_patch", "tool.output", "data", "Success", 10U);
    FEED("s", "message", "agent_message", "tool.completed", NULL, "", 10U);
    FEED("s", "message", "agent_message", "tool.output", "data",
         "{\"status\":\"delivered\",\"recipient\":\"cai.test\"}", 4096U);
    FEED("s", "mcp", "mcp_server_tool", "tool.completed", NULL, "", 10U);
    FEED("s", "mcp", "mcp_server_tool", "tool.output", "data",
         "{\"isError\":true,\"content\":[]}", 2U);
  }
  assert(strstr(f.text, "* Read src/main.c\n"));
  assert(!strstr(f.text, "private file content"));
  assert(strstr(f.text, "* Reasoning requested high (high): medium -> high\n"));
  assert(!strstr(f.text, "Accepted reasoning request"));
  assert(!strstr(f.text, "Completed set_reasoning"));
  assert(!strstr(f.text, "\nok\n"));
  assert(strstr(f.text, "* Edited x.c"));
  assert(strstr(f.text, "  21 -old"));
  assert(strstr(f.text, "  21 +new"));
  assert(strstr(f.text, "* Failed apply_patch\n"));
  assert(strstr(f.text, "Patch does not match."));
  assert(strstr(f.text, "* Used web search\n"));
  assert(strstr(f.text, "* Partial output from interrupted command\n"));
  assert(strstr(f.text, ">     command interrupted\n\n"));
  assert(strstr(f.text, "partial command text\n"));
  assert(strstr(f.text, "* Edited original.c\n"));
  assert(strstr(f.text, "+retained"));
  assert(strstr(f.text, "* Delivered message to cai.test\n"));
  assert(!strstr(f.text, "\"recipient\""));
  assert(strstr(f.text, "* MCP failed mcp_server_tool\n"));
  close_fixture(&f);
}
static void streaming_and_errors(void) {
  fixture f;
  cai_execution_record r;
  int handled;
  open_fixture(&f, 1);
  FEED("s", "c", "exec_command", "tool.arguments", "data",
       "{\"cmd\":\"stream\"}", 4096U);
  FEED("s", "c", "exec_command", "tool.completed", NULL, "", 4096U);
  FEED("s", "c", "exec_command", "tool.output", "data",
       "{\"output\":\"ready\\n\",\"exit_code\":0}", 4096U);
  f.phase = 1;
  memset(&r, 0, sizeof(r));
  r.session_id = "s";
  r.call_id = "c";
  r.tool_name = "exec_command";
  r.kind = "tool.output";
  r.field = "data";
  strcpy(r.data, "{\"output\":\"ready\\n");
  assert(cai_cli_replay_tools_render(f.tools, &r, f.display, f.mode, 72U,
                                     markdown, NULL, &f, &handled,
                                     &f.error) == CAI_OK);
  assert(strstr(f.text, "ready\n")); /* Before EOF or the closing string. */
  r.offset = strlen(r.data);
  strcpy(r.data, "\",\"exit_code\":0}");
  r.final = 1;
  assert(cai_cli_replay_tools_render(f.tools, &r, f.display, f.mode, 72U,
                                     markdown, NULL, &f, &handled,
                                     &f.error) == CAI_OK);
  f.fail = 1;
  r.offset = 0U;
  assert(cai_cli_replay_tools_render(f.tools, &r, f.display, f.mode, 72U,
                                     markdown, NULL, &f, &handled,
                                     &f.error) == CAI_ERR_TRANSPORT);
  close_fixture(&f);
}
static void streamed_markdown(void) {
  fixture f;
  int phase;
  open_fixture(&f, 0);
  for (phase = 0; phase < 2; phase++) {
    f.phase = phase;
    FEED("s", "md", "custom_tool", "tool.arguments", "data",
         "{\"path\":\"unrelated label\"}", 1U);
    FEED("s", "md", "custom_tool", "tool.completed", NULL, "", 1U);
    FEED("s", "md", "custom_tool", "tool.output", "data",
         "## Report\n\n**details**\n", 1U);
    FEED("s", "failure", "run_review", "tool.failed", "message",
         "pouch lease already held", 1U);
  }
  assert(
      strstr(f.text, "* Completed custom_tool\n## Report\n\n**details**\n\n"));
  assert(!strstr(f.text, "unrelated label"));
  assert(strstr(f.text,
                "* Failed run_review\n>     pouch lease already held\n\n"));
  close_fixture(&f);
}
static void large_output(void) {
  fixture f;
  cai_execution_record r;
  size_t offset;
  int phase, i, handled;
  open_fixture(&f, 0);
  for (phase = 0; phase < 2; phase++) {
    f.phase = phase;
    FEED("s", "large", "exec_command", "tool.arguments", "data",
         "{\"cmd\":\"large output\"}", 4096U);
    FEED("s", "large", "exec_command", "tool.completed", NULL, "", 4096U);
    memset(&r, 0, sizeof(r));
    r.session_id = "s";
    r.call_id = "large";
    r.tool_name = "exec_command";
    r.kind = "tool.output";
    r.field = "data";
    strcpy(r.data, "{\"output\":\"");
    offset = 0U;
    for (i = 0; i < 130; i++) {
      r.offset = offset;
      if (!phase)
        assert(cai_cli_replay_tools_index(&f.tools, &r, ++f.sequence, 1U,
                                          &f.error) == CAI_OK);
      else
        assert(cai_cli_replay_tools_render(f.tools, &r, f.display, f.mode, 72U,
                                           markdown, NULL, &f, &handled,
                                           &f.error) == CAI_OK);
      offset += strlen(r.data);
      if (i == 128) {
        strcpy(r.data, "\",\"exit_code\":0}");
        r.final = 1;
      } else {
        size_t n;
        for (n = 0U; n < 4095U; n += 5U)
          memcpy(r.data + n, "row\\n", 5U);
        r.data[4095] = '\0';
      }
    }
  }
  assert(strstr(f.text, "* Ran large output (0ms)\nrow\n"));
  assert(strstr(f.text, "output omitted"));
  assert(f.length < 1024U);
  assert(cai_cli_replay_tools_finish(f.tools, &f.error) == CAI_OK);
  close_fixture(&f);
}
static void invalid_output(void) {
  fixture f;
  int phase;
  open_fixture(&f, 0);
  for (phase = 0; phase < 2; phase++) {
    f.phase = phase;
    FEED("s", "bad", "exec_command", "tool.arguments", "data",
         "{\"cmd\":\"broken result\"}", 4096U);
    FEED("s", "bad", "exec_command", "tool.completed", NULL, "", 4096U);
    FEED("s", "bad", "exec_command", "tool.output", "data",
         "{\"output\":\"unfinished", 2U);
  }
  assert(strstr(f.text, "* Failed to replay broken result"));
  assert(strstr(f.text, "Saved command output is incomplete or invalid."));
  assert(
      strstr(f.text, ">     Saved command output is incomplete or invalid."));
  assert(cai_cli_replay_tools_finish(f.tools, &f.error) == CAI_OK);
  close_fixture(&f);
}
static void call_timestamps(void) {
  fixture f;
  char stamp[CAI_DTG_CAPACITY], finished[CAI_DTG_CAPACITY], expected[128];
  int phase;
  open_fixture(&f, 0);
  for (phase = 0; phase < 2; phase++) {
    f.phase = phase;
    f.timestamp_ns = 1793622600000000000ULL;
    FEED("s", "clock", "mcp_fixture", "tool.started", NULL, "", 4096U);
    f.timestamp_ns += 120000000000ULL;
    FEED("s", "clock", "mcp_fixture", "tool.completed", NULL, "", 4096U);
    FEED("s", "clock", "mcp_fixture", "tool.output", "data",
         "{\"content\":[{\"type\":\"text\",\"text\":\"short result\"}]}", 1U);
  }
  assert(cai_dtg_format_time((time_t)1793622600, time(NULL), 1, stamp,
                             sizeof(stamp)) == CAI_DTG_OK);
  assert(cai_dtg_format_time((time_t)1793622720, time(NULL), 1, finished,
                             sizeof(finished)) == CAI_DTG_OK);
  snprintf(expected, sizeof(expected), "* %s MCP mcp_fixture", stamp);
  assert(strstr(f.text, expected) != NULL);
  assert(strstr(f.text, finished) == NULL);
  close_fixture(&f);
}
/** A replay prints the command name before output even when a yielded
 * result will only acquire its exit status during a later write_stdin.
 */
static void following(void) {
  fixture f;
  open_fixture(&f, 0);
  f.phase = 2;
  f.replay = 1;
  FEED("s", "exec", "exec_command", "tool.started", NULL, "", 1U);
  FEED("s", "exec", "exec_command", "tool.arguments", "data",
       "{\"cmd\":\"printf progress\"}", 1U);
  FEED("s", "exec", "exec_command", "tool.completed", NULL, "", 1U);
  FEED(
      "s", "exec", "exec_command", "tool.output", "data",
      "{\"session_id\":\"slot\",\"output\":\"progress\\n\",\"duration_ms\":50}",
      1U);
  assert(strstr(f.text, "* Ran printf progress\nprogress\n") != NULL &&
         strstr(f.text, "Running") == NULL);
  FEED("s", "wait", "write_stdin", "tool.started", NULL, "", 1U);
  FEED("s", "wait", "write_stdin", "tool.arguments", "data",
       "{\"session_id\":\"slot\"}", 1U);
  FEED("s", "wait", "write_stdin", "tool.completed", NULL, "", 1U);
  FEED("s", "wait", "write_stdin", "tool.output", "data",
       "{\"output\":\"done\\n\",\"exit_code\":2,\"signal\":0,\"duration_ms\":"
       "1300}",
       1U);
  assert(strstr(f.text, "done\n\n* Failed printf progress (exit 2)\n") != NULL);
  assert(strstr(f.text, "exit=") == NULL && strstr(f.text, "signal=") == NULL);
  assert(strstr(strstr(f.text, "Ran") + 3U, "Ran") == NULL);
  FEED("s", "next", "exec_command", "tool.arguments", "data",
       "{\"cmd\":\"cat HELLO.md\"}", 4096U);
  FEED("s", "next", "exec_command", "tool.output", "data",
       "{\"session_id\":\"next-slot\",\"exit_code\":0,\"output\":\"# Hello "
       "world\\n\","
       "\"duration_ms\":10}",
       4096U);
  assert(strstr(f.text, "* Ran cat HELLO.md (10ms)\n# Hello world\n") != NULL);
  FEED("s", "split", "exec_command", "tool.arguments", "data",
       "{\"cmd\":\"split command\"}", 4096U);
  FEED("s", "split", "exec_command", "tool.output", "data",
       "{\"exit_code\":0,\"duration_ms\":90,\"output\":\"first line\\nsecond "
       "line\\nthird line\\n"
       "fourth line\\nfifth line\\n\"}",
       64U);
  assert(
      strstr(f.text, "* Ran split command (90ms)\nfirst line\nsecond line\n") !=
      NULL);
  close_fixture(&f);
}
static void following_subagents(void) {
  fixture f;
  open_fixture(&f, 0);
  f.phase = 2;
  FEED("s", "review", "run_review", "tool.started", NULL, "", 1U);
  assert(strstr(f.text, "Starting run_review") != NULL &&
         strstr(f.text, "Completed") == NULL);
  FEED("s", "review", "run_review", "tool.completed", NULL, "", 1U);
  assert(strstr(f.text, "Completed run_review") != NULL);
  FEED("s", "worker", "run_worker", "tool.started", NULL, "", 1U);
  assert(strstr(f.text, "Starting run_worker") != NULL);
  FEED("s", "worker", "run_worker", "tool.completed", NULL, "", 1U);
  assert(strstr(f.text, "Completed run_worker") != NULL);
  FEED("s", "failed-review", "run_review", "tool.started", NULL, "", 1U);
  FEED("s", "failed-review", "run_review", "tool.failed", "message",
       "failure details", 1U);
  {
    size_t length = f.length;
    FEED("s", "failed-review", "run_review", "tool.partial_output", "data", "",
         1U);
    assert(f.length == length);
  }
  close_fixture(&f);
}

static void interrupted_after_busy(void) {
  fixture f;
  const char *busy, *interrupted;
  char outcome[128], stamp[CAI_DTG_CAPACITY], expected[128];
  const time_t finished = (time_t)1793622720;
  const time_t started = finished - 120;
  open_fixture(&f, 0);
  f.phase = 2;
  f.replay = 1;
  f.timestamp_ns = (unsigned long long)started * 1000000000ULL;
  FEED("s", "running", "exec_command", "tool.arguments", "data",
       "{\"cmd\":\"wait for signal\"}", 4096U);
  FEED("s", "running", "exec_command", "tool.output", "data",
       "{\"session_id\":\"terminal-3\",\"output\":\"waiting\\n\"}", 4096U);
  FEED("s", "busy", "exec_command", "tool.arguments", "data",
       "{\"cmd\":\"cat HELLO.md\"}", 4096U);
  FEED("s", "busy", "exec_command", "tool.output", "data",
       "{\"accepted\":false,\"session_id\":\"terminal-3\","
       "\"active_command\":\"wait for signal\",\"output\":\"\"}",
       4096U);
  FEED("s", "stop", "write_stdin", "tool.arguments", "data",
       "{\"session_id\":\"terminal-3\"}", 4096U);
  snprintf(outcome, sizeof(outcome),
           "{\"session_id\":\"terminal-3\",\"signal\":%d,\"output\":\"\"}",
           SIGINT);
  f.timestamp_ns = (unsigned long long)finished * 1000000000ULL;
  FEED("s", "stop", "write_stdin", "tool.output", "data", outcome, 4096U);
  assert(cai_dtg_format_time(started, time(NULL), 1, stamp, sizeof(stamp)) ==
         CAI_DTG_OK);
  snprintf(expected, sizeof(expected), "* %s Ran wait for signal\nwaiting\n",
           stamp);
  assert(strstr(f.text, expected) != NULL);
  assert(cai_dtg_format_time(finished, time(NULL), 1, stamp, sizeof(stamp)) ==
         CAI_DTG_OK);
  snprintf(expected, sizeof(expected),
           "* %s Interrupted wait for signal (SIGINT)\n", stamp);
  busy = strstr(f.text, " Busy command not started\n");
  interrupted = strstr(f.text, expected);
  assert(busy != NULL && interrupted != NULL && busy < interrupted);
  assert(strstr(f.text, "exit=") == NULL && strstr(f.text, "signal=") == NULL);
  close_fixture(&f);
}

static void following_cache(void) {
  fixture f;
  unsigned int i;
  char id[32];
  open_fixture(&f, 0);
  f.phase = 2;
  FEED("s", "live", "exec_command", "tool.arguments", "data",
       "{\"cmd\":\"kept command\"}", 1U);
  FEED("s", "live", "exec_command", "tool.completed", NULL, "", 1U);
  FEED("s", "live", "exec_command", "tool.output", "data",
       "{\"session_id\":\"active\",\"output\":\"before\\n\"}", 1U);
  for (i = 0U; i < 300U; ++i) {
    snprintf(id, sizeof(id), "completed-%u", i);
    FEED("s", id, "list_files", "tool.completed", NULL, "", 1U);
  }
  FEED("s", "tail", "write_stdin", "tool.arguments", "data",
       "{\"session_id\":\"active\"}", 1U);
  FEED("s", "tail", "write_stdin", "tool.completed", NULL, "", 1U);
  FEED("s", "tail", "write_stdin", "tool.output", "data",
       "{\"output\":\"after\\n\",\"exit_code\":0,\"duration_ms\":30}", 1U);
  assert(strstr(f.text, "Ran kept command (30ms)") != NULL);
  close_fixture(&f);
  open_fixture(&f, 0);
  f.phase = 2;
  FEED("s", "failed-sink", "exec_command", "tool.arguments", "data",
       "{\"cmd\":\"sink failure\"}", 1U);
  f.fail = 1;
  assert(record(&f, "s", "failed-sink", "exec_command", "tool.output", "data",
                "{\"output\":\"body\",\"exit_code\":0}",
                1U) == CAI_ERR_TRANSPORT);
  close_fixture(&f);
}

static void live_ranges(void) {
  int order;
  for (order = 0; order < 3; ++order) {
    fixture *f = calloc(1U, sizeof(*f));
    cai_transcript_event span;
    const char *body =
        "{\"session_id\":\"slot\",\"command_id\":7,\"output_offset\":0,"
        "\"output\":\"PFX\\nTAIL\\n\",\"exit_code\":0,\"duration_ms\":50}";
    const char *p;
    assert(f != NULL);
    open_fixture(f, 1);
    f->phase = 2;
    assert(record(f, "s", "exec", "exec_command", "tool.started", NULL, "",
                  1U) == CAI_OK);
    assert(record(f, "s", "exec", "exec_command", "tool.arguments", "data",
                  "{\"cmd\":\"run fixture\"}", 1U) == CAI_OK);
    memset(&span, 0, sizeof(span));
    span.kind = CAI_TRANSCRIPT_TERMINAL_OUTPUT;
    span.session = "s";
    span.call_id = "exec";
    span.terminal_id = "slot";
    span.sequence = 7U;
    span.data = "PFX\n";
    span.length = 4U;
    if (order == 0) {
      assert(cai_cli_replay_tools_live(f->tools, &span, f->display,
                                       &f->error) == CAI_OK);
      assert(strstr(f->text, "PFX\n") != NULL);
      /* Duplicate and foreign-source spans never display another copy. */
      assert(cai_cli_replay_tools_live(f->tools, &span, f->display,
                                       &f->error) == CAI_OK);
      span.session = "other";
      assert(cai_cli_replay_tools_live(f->tools, &span, f->display,
                                       &f->error) == CAI_OK);
      span.session = "s";
    } else if (order == 2) {
      span.offset = 8U; /* Missed prefix: wait for the durable result. */
      assert(cai_cli_replay_tools_live(f->tools, &span, f->display,
                                       &f->error) == CAI_OK);
      assert(strstr(f->text, "PFX\n") == NULL);
      span.offset = 0U;
    }
    assert(record(f, "s", "exec", "exec_command", "tool.completed", NULL, "",
                  1U) == CAI_OK);
    assert(record(f, "s", "exec", "exec_command", "tool.output", "data", body,
                  1U) == CAI_OK);
    if (order == 1)
      assert(cai_cli_replay_tools_live(f->tools, &span, f->display,
                                       &f->error) == CAI_OK);
    p = strstr(f->text, "PFX\n");
    assert(p != NULL && strstr(p + 4U, "PFX\n") == NULL);
    p = strstr(f->text, "TAIL\n");
    assert(p != NULL && strstr(p + 5U, "TAIL\n") == NULL);
    assert(strstr(f->text, "Ran run fixture (50ms)") != NULL);
    close_fixture(f);
    free(f);
  }
}

static void network_chunks(void) {
  size_t steps[] = {1U, 127U, 4096U};
  size_t i;
  int following;
  char *body = malloc(10000U);
  assert(body != NULL);
  strcpy(body, "{\"content\":\"");
  memset(body + strlen(body), 'x', 9000U);
  strcpy(body + 9012U, "\",\"bytes\":9000,\"events\":3}");
  for (following = 0; following < 2; following++)
    for (i = 0U; i < sizeof(steps) / sizeof(steps[0]); i++) {
      fixture *f = calloc(1U, sizeof(*f));
      int phase;
      assert(f != NULL);
      open_fixture(f, 0);
      for (phase = following ? 2 : 0; phase <= (following ? 2 : 1); phase++) {
        f->phase = phase;
        assert(record(f, "s", "net", "event_stream_listen", "tool.started",
                      NULL, "", steps[i]) == CAI_OK);
        assert(record(f, "s", "net", "event_stream_listen", "tool.completed",
                      NULL, "", steps[i]) == CAI_OK);
        assert(record(f, "s", "net", "event_stream_listen", "tool.output",
                      "data", body, steps[i]) == CAI_OK);
        assert(record(f, "s", "invalid-net", "event_stream_listen",
                      "tool.output", "data", "{\"content\":\"unfinished",
                      steps[i]) == CAI_OK);
      }
      assert(strstr(f->text, "Observed multicast events") != NULL);
      assert(strstr(f->text, "9000 bytes, 3 events") != NULL);
      assert(strstr(f->text, "\"content\"") == NULL && f->length < 2000U);
      assert(strstr(f->text,
                    "Network tool receipt is invalid or incomplete.") != NULL);
      assert(strstr(f->text, "unfinished") == NULL);
      close_fixture(f);
      free(f);
    }
  free(body);
}
int main(void) {
  workspace_commands();
  network_chunks();
  live_ranges();
  call_timestamps();
  commands(0, 1U);
  commands(1, 3U);
  commands(0, 4096U);
  native_tools();
  streaming_and_errors();
  streamed_markdown();
  large_output();
  invalid_output();
  following();
  following_subagents();
  interrupted_after_busy();
  following_cache();
  puts("replay tool presentation passed");
  return 0;
}
