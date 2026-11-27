#include "../cli/theme.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct capture {
  char bytes[16384];
  size_t length;
  int fail;
} capture;

static int write_capture(void *context, const void *bytes, size_t length,
                         cai_error *error) {
  capture *out = context;
  (void)error;
  if (out->fail || length >= sizeof(out->bytes) - out->length)
    return CAI_ERR_TRANSPORT;
  memcpy(out->bytes + out->length, bytes, length);
  out->length += length;
  out->bytes[out->length] = '\0';
  return CAI_OK;
}

static void test_offsets(void) {
  static const long long offsets[] = {1LL,    -1LL,      -300LL,
                                      1234LL, LLONG_MIN, LLONG_MAX};
  cai_cli_theme base, result, roundtrip;
  const char **names;
  size_t i, j, n = 0U;
  mdf_options options;
  names = malloc(mdf_theme_count() * sizeof(*names));
  assert(names != NULL);
  for (i = 0U; i < mdf_theme_count(); i++)
    if (strcmp(mdf_theme_name(i), "boring") != 0)
      names[n++] = mdf_theme_name(i);
  assert(n > 1U);
  assert(cai_cli_theme_parse("riced", &base) == NULL);
  for (i = 0U; i < n; i++) {
    base.markdown = names[i];
    for (j = 0U; j < sizeof(offsets) / sizeof(offsets[0]); j++) {
      long long expected =
          ((long long)i + offsets[j] % (long long)n + (long long)n) %
          (long long)n;
      cai_cli_theme_offset(&base, offsets[j], &result);
      assert(strcmp(result.markdown, names[(size_t)expected]) == 0);
      assert(result.prompt == base.prompt && result.ascii == base.ascii);
      cai_cli_theme_offset(&result, -(offsets[j] % (long long)n), &roundtrip);
      assert(strcmp(roundtrip.markdown, base.markdown) == 0);
    }
    cai_cli_theme_offset(&base, (long long)n, &result);
    assert(strcmp(result.markdown, base.markdown) == 0);
  }
  assert(cai_cli_theme_parse("plain", &base) == NULL);
  cai_cli_theme_offset(&base, 1234LL, &result);
  assert(result.ascii && result.prompt == SL_PROMPT_THEME_PLAIN);
  mdf_options_init(&options);
  cai_cli_theme_markdown(&result, &options);
  assert(options.ansi_mode == MDF_ANSI_OFF);
  free(names);
}

static void test_tool_palettes(capture *out, cai_sink *sink, cai_error *error) {
  cai_tool_display_config config;
  cai_tool_display *display = NULL;
  cai_agent_runtime_event event;
  cai_cli_theme theme;
  mdf_theme_palette palette;
  size_t i;
  char expected[256];
  memset(&config, 0, sizeof(config));
  config.sink = sink;
  config.color = 1;
  assert(cai_tool_display_new(&config, &display, error) == CAI_OK);
  assert(cai_cli_theme_parse("default", &theme) == NULL);
  for (i = 0U; i < mdf_theme_count(); i++) {
    theme.markdown = mdf_theme_name(i);
    assert(mdf_theme_get_palette(theme.markdown, &palette) == MDF_OK);
    assert(cai_cli_theme_tools(&theme, display, error) == CAI_OK);
    out->length = 0U;
    out->bytes[0] = '\0';
    memset(&event, 0, sizeof(event));
    event.type = CAI_AGENT_EVENT_TOOL_CALL_COMPLETED;
    event.tool_action = CAI_AGENT_TOOL_ACTION_READ;
    event.tool_name = "read_file";
    event.tool_path = "file.txt";
    event.tool_call_id = "palette";
    event.runtime_session_id = "session";
    assert(cai_tool_display_event(display, &event, error) == CAI_OK);
    snprintf(expected, sizeof(expected),
             "\033[0m%sRead \033[0;1m%sfile.txt\033[0m\n", palette.heading[2],
             palette.heading[1]);
    assert(strstr(out->bytes, expected) != NULL);
    event.terminal_duration_ms = 23U;
    assert(cai_tool_display_replay_begin(display, &event, "Ran", "command", 1,
                                         error) == CAI_OK);
    snprintf(expected, sizeof(expected),
             "\033[0m%sRan \033[0;1m%scommand\033[0m%s (23ms)\033[0m\n",
             palette.heading[2], palette.heading[1], palette.heading[2]);
    assert(strstr(out->bytes, expected) != NULL);
    event.type = CAI_AGENT_EVENT_TERMINAL_COMMAND_COMPLETED;
    event.terminal_has_exit_code = 1;
    assert(cai_tool_display_event(display, &event, error) == CAI_OK);
  }
  cai_tool_display_close(display);
}

static void test_changes(void) {
  static const char *const invalid[] = {
      "",          ":no-such-theme",   "no-such-theme:",  "::",
      "default::", ":ascii:",          "default:unknown", " default:",
      "default :", ":ayu-mirage extra"};
  cai_cli_theme current, result, saved;
  char text[128];
  size_t i;
  assert(cai_cli_theme_parse("riced:iosvkem", &current) == NULL);
  for (i = 0U; i < mdf_theme_count(); ++i) {
    assert(snprintf(text, sizeof(text), ":%s", mdf_theme_name(i)) <
           (int)sizeof(text));
    assert(cai_cli_theme_change(text, &current, &result) == NULL);
    assert(result.prompt == current.prompt && !result.ascii &&
           strcmp(result.markdown, mdf_theme_name(i)) == 0);
  }
  assert(cai_cli_theme_change(":AYU-MIRAGE", &current, &current) == NULL);
  assert(current.prompt == SL_PROMPT_THEME_RICED && !current.ascii &&
         strcmp(current.markdown, "ayu-mirage") == 0);
  assert(cai_cli_theme_change("DEFAULT:", &current, &current) == NULL);
  assert(current.prompt == SL_PROMPT_THEME_DEFAULT && !current.ascii &&
         strcmp(current.markdown, "ayu-mirage") == 0);
  saved = current;
  assert(cai_cli_theme_change(":", &current, &current) == NULL);
  assert(current.prompt == saved.prompt && current.markdown == saved.markdown &&
         current.ascii == saved.ascii);
  assert(cai_cli_theme_change("default", &current, &current) == NULL);
  assert(strcmp(current.markdown, "default") == 0 && !current.ascii);
  assert(cai_cli_theme_change(":ascii", &current, &current) == NULL);
  assert(current.prompt == SL_PROMPT_THEME_DEFAULT && current.ascii &&
         current.markdown == NULL);
  assert(cai_cli_theme_change("monogreen:", &current, &current) == NULL);
  assert(current.prompt == SL_PROMPT_THEME_MONOGREEN && current.ascii &&
         current.markdown == NULL);
  /* ASCII keeps its policy even when a rotation has selected a palette. */
  cai_cli_theme_offset(&current, 1LL, &current);
  saved = current;
  assert(cai_cli_theme_change("default:", &current, &current) == NULL);
  assert(current.prompt == SL_PROMPT_THEME_DEFAULT &&
         current.markdown == saved.markdown && current.ascii);
  for (i = 0U; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
    saved = current;
    assert(cai_cli_theme_change(invalid[i], &current, &current) != NULL);
    assert(current.prompt == saved.prompt &&
           current.markdown == saved.markdown && current.ascii == saved.ascii);
  }
  assert(cai_cli_theme_change(":default", NULL, &current) != NULL);
  assert(current.prompt == saved.prompt && current.markdown == saved.markdown &&
         current.ascii == saved.ascii);
  assert(cai_cli_theme_change("default", &current, NULL) != NULL);
}

typedef struct completion_capture {
  char **names;
  size_t count, capacity, fail_at;
} completion_capture;

static int collect_completion(const char *text, void *context) {
  completion_capture *out = context;
  cai_cli_theme base, result;
  const char *argument = strchr(text, ' ');
  size_t i, length = strlen(text);
  if (out->count == out->fail_at)
    return SL_ERROR_IO;
  assert(out->count < out->capacity && argument != NULL);
  assert(cai_cli_theme_parse("default", &base) == NULL);
  assert(cai_cli_theme_change(argument + 1U, &base, &result) == NULL);
  for (i = 0U; i < out->count; ++i)
    assert(strcmp(out->names[i], text) != 0);
  out->names[out->count] = malloc(length + 1U);
  assert(out->names[out->count] != NULL);
  memcpy(out->names[out->count++], text, length + 1U);
  return SL_OK;
}

static void expect_completion(const completion_capture *out,
                              const char *command, const char *prompt,
                              const char *markdown) {
  char expected[128];
  size_t i;
  int n =
      snprintf(expected, sizeof(expected), "%s %s%s%s", command, prompt,
               markdown != NULL ? ":" : "", markdown != NULL ? markdown : "");
  assert(n > 0 && (size_t)n < sizeof(expected));
  for (i = 0U; i < out->count; ++i)
    if (strcmp(out->names[i], expected) == 0)
      return;
  assert(!"missing theme completion");
}

static void clear_completions(completion_capture *out) {
  while (out->count != 0U)
    free(out->names[--out->count]);
}

static void test_completions(void) {
  static const char *const aliases[] = {
      "default",    "plain",     "accent", "dracula", "gruvbox",
      "monochrome", "monogreen", "outrun", "riced",   "synthwave"};
  static const char *const commands[] = {"/theme", "/t"};
  size_t i, j, k, n = sizeof(aliases) / sizeof(aliases[0]);
  completion_capture out = {0};
  out.capacity = 2U * (n + (n + 1U) * (mdf_theme_count() + 2U));
  out.fail_at = (size_t)-1;
  out.names = calloc(out.capacity, sizeof(*out.names));
  assert(out.names != NULL);
  assert(cai_cli_theme_completions(collect_completion, &out) == SL_OK);
  assert(out.count == out.capacity);
  for (k = 0U; k < sizeof(commands) / sizeof(commands[0]); ++k)
    for (i = 0U; i <= n; ++i) {
      const char *prompt = i < n ? aliases[i] : "";
      if (i < n)
        expect_completion(&out, commands[k], prompt, NULL);
      expect_completion(&out, commands[k], prompt, "");
      expect_completion(&out, commands[k], prompt, "ascii");
      for (j = 0U; j < mdf_theme_count(); ++j)
        expect_completion(&out, commands[k], prompt, mdf_theme_name(j));
    }
  clear_completions(&out);
  /* Fail immediately and partway through each command's candidates. */
  for (i = 0U; i < 3U; ++i) {
    out.fail_at = i == 0U ? 0U : i == 1U ? 7U : out.capacity - 1U;
    assert(cai_cli_theme_completions(collect_completion, &out) == SL_ERROR_IO);
    assert(out.count == out.fail_at);
    clear_completions(&out);
  }
  assert(cai_cli_theme_completions(NULL, &out) == SL_ERROR_INVALID);
  free(out.names);
}

int main(void) {
  static const struct {
    const char *alias, *markdown;
    sl_prompt_theme_t prompt;
  } pairs[] = {{"synthwave", "synthwave-84", SL_PROMPT_THEME_SYNTHWAVE},
               {"plain", "ascii", SL_PROMPT_THEME_PLAIN},
               {"accent", "night-owl", SL_PROMPT_THEME_ACCENT},
               {"dracula", "dracula", SL_PROMPT_THEME_DRACULA},
               {"gruvbox", "gruvbox", SL_PROMPT_THEME_GRUVBOX},
               {"monochrome", "horizon", SL_PROMPT_THEME_MONOCHROME},
               {"monogreen", "everforest", SL_PROMPT_THEME_MONOGREEN},
               {"outrun", "outrun-electric", SL_PROMPT_THEME_OUTRUN},
               {"riced", "catppuccin-mocha", SL_PROMPT_THEME_RICED},
               {"default", "default", SL_PROMPT_THEME_DEFAULT}};
  static const char *const invalid[] = {"",
                                        ":dracula",
                                        "riced:",
                                        ":",
                                        "riced:dracula:default",
                                        "unknown",
                                        "unknown:dracula",
                                        "riced:unknown",
                                        "dracula ",
                                        " dracula"};
  cai_cli_theme theme, explicit_theme;
  mdf_options options;
  cai_error error;
  cai_sink_callbacks callbacks;
  cai_sink *sink = NULL;
  capture out;
  char pair[128];
  size_t i;
  test_offsets();
  test_changes();
  test_completions();
  for (i = 0U; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
    assert(cai_cli_theme_parse(pairs[i].alias, &theme) == NULL);
    assert(theme.prompt == pairs[i].prompt);
    assert(strcmp(cai_cli_theme_prompt_name(&theme), pairs[i].alias) == 0);
    assert(theme.ascii == (strcmp(pairs[i].markdown, "ascii") == 0));
    if (!theme.ascii)
      assert(strcmp(theme.markdown, pairs[i].markdown) == 0);
    snprintf(pair, sizeof(pair), "%s:%s", pairs[i].alias, pairs[i].markdown);
    assert(cai_cli_theme_parse(pair, &explicit_theme) == NULL);
    assert(theme.prompt == explicit_theme.prompt &&
           theme.ascii == explicit_theme.ascii);
    if (!theme.ascii)
      assert(strcmp(theme.markdown, explicit_theme.markdown) == 0);
    mdf_options_init(&options);
    cai_cli_theme_markdown(&theme, &options);
    assert(options.theme_name == theme.markdown);
    if (theme.ascii)
      assert(options.ansi_mode == MDF_ANSI_OFF);
  }
  assert(cai_cli_theme_parse("RICED:IOSVKEM", &theme) == NULL);
  assert(theme.prompt == SL_PROMPT_THEME_RICED &&
         strcmp(theme.markdown, "iosvkem") == 0);
  assert(cai_cli_theme_parse(NULL, &theme) == NULL &&
         theme.prompt == SL_PROMPT_THEME_DEFAULT);
  for (i = 0U; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
    explicit_theme = theme;
    assert(cai_cli_theme_parse(invalid[i], &theme) != NULL);
    assert(theme.prompt == explicit_theme.prompt &&
           theme.markdown == explicit_theme.markdown);
  }
  cai_error_init(&error);
  memset(&out, 0, sizeof(out));
  memset(&callbacks, 0, sizeof(callbacks));
  callbacks.context = &out;
  callbacks.write = write_capture;
  assert(cai_sink_from_callbacks(&callbacks, &sink, &error) == CAI_OK);
  assert(cai_cli_theme_list(sink, &error) == CAI_OK);
  for (i = 0U; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
    snprintf(pair, sizeof(pair), "%s:%s", pairs[i].alias, pairs[i].markdown);
    assert(strstr(out.bytes, pair) != NULL);
  }
  assert(strstr(out.bytes,
                "ascii (escape-free UTF-8 Markdown, not a color theme)") !=
         NULL);
  for (i = 0U; i < mdf_theme_count(); i++) {
    snprintf(pair, sizeof(pair), "  %s\n", mdf_theme_name(i));
    assert(strstr(strstr(out.bytes, "libmdf themes:\n"), pair) != NULL);
  }
  out.length = 0U;
  assert(cai_cli_theme_parse("riced:iosvkem", &theme) == NULL);
  assert(cai_cli_theme_describe(&theme, 0, sink, &error) == CAI_OK);
  assert(strstr(out.bytes, "Current: `riced:iosvkem`") != NULL);
  for (i = 0U; i < sizeof(pairs) / sizeof(pairs[0]); i++) {
    snprintf(pair, sizeof(pair), "`%s:%s`", pairs[i].alias, pairs[i].markdown);
    assert(strstr(out.bytes, pair) != NULL);
  }
  for (i = 0U; i < mdf_theme_count(); i++) {
    snprintf(pair, sizeof(pair), "`%s`", mdf_theme_name(i));
    assert(strstr(strstr(out.bytes, "### Libmdf themes\n"), pair) != NULL);
  }
  out.length = 0U;
  assert(cai_cli_theme_parse("dracula:ascii", &theme) == NULL);
  assert(cai_cli_theme_describe(&theme, 1, sink, &error) == CAI_OK);
  assert(strstr(out.bytes, "Current: `dracula:ascii`") != NULL);
  assert(strstr(out.bytes, "`NO_COLOR` is set") != NULL);
  out.fail = 1;
  assert(cai_cli_theme_list(sink, &error) == CAI_ERR_TRANSPORT);
  assert(cai_cli_theme_describe(&theme, 0, sink, &error) == CAI_ERR_TRANSPORT);
  out.fail = 0;
  test_tool_palettes(&out, sink, &error);
  cai_sink_close(sink);
  cai_error_cleanup(&error);
  return 0;
}
