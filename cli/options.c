#include "options.h"
#include "typing.h"
#include <cai/app.h>

#include <cai/models.h>
#include <cai/version.h>

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void cai_cli_option_error(cai_cli_options *options, const char *format,
                                 ...) {
  va_list arguments;
  va_start(arguments, format);
  {
    size_t n =
        (size_t)snprintf(options->diagnostic, sizeof(options->diagnostic),
                         "%s: ", options->program_name);
    if (n < sizeof(options->diagnostic))
      vsnprintf(options->diagnostic + n, sizeof(options->diagnostic) - n,
                format, arguments);
  }
  va_end(arguments);
  options->diagnostic[strcspn(options->diagnostic, "\n")] = '\0';
}
void cai_cli_options_mark_owner(cai_cli_options *options, size_t offset) {
#define CAI_CLI_OWNER_MARK(section, key, member, type)                         \
  if (offset == offsetof(cai_cli_options, member))                             \
    options->owner_explicit[CAI_CLI_OWNER_##member] = 1U;
  CAI_CLI_OWNER_FIELDS(CAI_CLI_OWNER_MARK)
#undef CAI_CLI_OWNER_MARK
}

void cai_cli_options_init(cai_cli_options *options) {
  size_t i;
  memset(options, 0, sizeof(*options));
  options->program_name = CAI_APP_DEFAULT_PROGRAM_NAME;
  options->invocation_name = CAI_APP_DEFAULT_PROGRAM_NAME;
  for (i = 0U; options->program_name[i] != '\0'; i++) {
    char c = options->program_name[i];
    options->environment_prefix[i] = c == '-' ? '_'
                                     : c >= 'a' && c <= 'z'
                                         ? (char)(c - 'a' + 'A')
                                         : c;
  }
  options->environment_prefix[i++] = '_';
  options->environment_prefix[i] = '\0';
  snprintf(options->default_api_key_env, sizeof(options->default_api_key_env),
           "%sAPI_KEY", options->environment_prefix);
  options->provider = "siwc";
  options->model = CAI_MODEL_GPT_6_LUNA;
  options->reasoning_effort = "medium";
  options->normal_reasoning_effort = "medium";
  options->high_reasoning_effort = "high";
  options->reasoning_summary = "concise";
  options->todo_layout = "board";
  options->theme = "default";
  options->proto = "tcpv4";
  options->type_settings = options->remote_type_settings =
      CAI_CLI_TYPING_DEFAULT;
  options->event_multicast_base = "239.193.89.1";
  options->event_multicast_count = 254L;
  options->event_multicast_port = 49189L;
  options->ip_multicast_ttl = 1L;
  options->review_theme_offset = 1LL;
  options->status_fields = CAI_CLI_STATUS_DEFAULT_FIELDS;
  options->agents_store = options->sessions_store = options->messaging_store =
      "default";
  options->image_generation = 1;
  options->terminal = 1;
  options->yield_time_ms = CAI_TERMINAL_DEFAULT_YIELD_TIME_MS;
  options->shell_context = 1;
  options->shell_context_max_lines = 5000U;
  options->shell_context_max_bytes = 4U * 1024U * 1024U;
  options->review_subagent = 1;
  options->plugins = 1;
  options->subagent_steering = 1;
  options->capacity_retry = 1;
  options->chrome = 1;
  options->web_search = 1;
  options->mcp = 1;
  options->context = 1;
  options->messaging = 0;
  options->message_ack_timeout_ms = 300000L;
  options->replay_turns = 10L;
  options->prompt_history_limit = 200;
  options->conversation_retention_days = 30L;
  options->read_file = options->list_files = options->apply_patch = 1;
  options->view_image = options->goals = options->skills = 1;
}

static int cai_cli_one_of(const char *value, const char *const *values) {
  size_t i;
  for (i = 0U; values[i] != NULL; i++) {
    if (strcmp(value, values[i]) == 0)
      return 1;
  }
  return 0;
}

/* Value-taking short options may end a group. */
static int cai_cli_short_value_option(const char *flag) {
  size_t length;
  if (flag[0] != '-' || flag[1] == '\0' || flag[1] == '-')
    return 0;
  length = strlen(flag);
  switch (flag[length - 1U]) {
  case 'i':
  case 'g':
  case 't':
  case 'R':
  case 'D':
  case 'w':
  case 'c':
  case 's':
  case 'd':
  case 'z':
  case 'u':
  case 'I':
    return flag[length - 1U];
  default:
    return 0;
  }
}

/* Instruction selection uses this same parser: there is no second option
 * list that can mistake another flag's value for a startup prompt. */
static int cli_read_options(int argc, char *const *argv,
                            const cai_cli_options *defaults,
                            cai_cli_options *options, size_t instruction_index,
                            const char **instruction) {
  static const char *const efforts[] = {"none",   "minimal", "low",
                                        "medium", "high",    "xhigh",
                                        "max",    "ultra",   NULL};
  static const char *const summaries[] = {"none", "auto", "concise", "detailed",
                                          NULL};
  int i;
  size_t j;

  if (options == NULL) {
    return -1;
  }
  if (instruction != NULL)
    *instruction = NULL;
  if (defaults != NULL) {
    *options = *defaults;
    if (defaults->api_key_env == defaults->default_api_key_env)
      options->api_key_env = options->default_api_key_env;
  } else
    cai_cli_options_init(options);
  options->argc = argc;
  options->argv = argv;
  for (i = 1; i < argc; i++) {
    const char *flag;
    const char *value;
    const char **field;
    char short_flag[3];

    flag = argv[i];
    if (strcmp(flag, "--event-multicast") == 0) {
      options->event_multicast = "auto";
      if (i + 1 < argc && argv[i + 1][0] != '-')
        options->event_multicast = argv[++i];
      cai_cli_options_mark_owner(options,
                                 offsetof(cai_cli_options, event_multicast));
      continue;
    }
    if (strcmp(flag, "--disable-multicast-loop") == 0 ||
        strcmp(flag, "--no-disable-multicast-loop") == 0) {
      options->disable_multicast_loop =
          strcmp(flag, "--disable-multicast-loop") == 0;
      cai_cli_options_mark_owner(
          options, offsetof(cai_cli_options, disable_multicast_loop));
      continue;
    }
    if (strcmp(flag, "--event-multicast-count") == 0 ||
        strcmp(flag, "--event-multicast-port") == 0 ||
        strcmp(flag, "--ip-multicast-ttl") == 0) {
      char *end;
      long number;
      long *target;
      if (++i >= argc) {
        cai_cli_option_error(options, "%s requires an integer", flag);
        return -1;
      }
      errno = 0;
      number = strtol(argv[i], &end, 10);
      if (errno || end == argv[i] || *end || number < 1L || number > 65535L) {
        cai_cli_option_error(options, "%s requires 1..65535", flag);
        return -1;
      }
      target = strcmp(flag, "--event-multicast-count") == 0
                   ? &options->event_multicast_count
               : strcmp(flag, "--event-multicast-port") == 0
                   ? &options->event_multicast_port
                   : &options->ip_multicast_ttl;
      *target = number;
      cai_cli_options_mark_owner(options, (size_t)((unsigned char *)target -
                                                   (unsigned char *)options));
      continue;
    }
    if (strcmp(flag, "--network-tools") == 0 ||
        strcmp(flag, "--no-network-tools") == 0) {
      options->network_tools = strcmp(flag, "--network-tools") == 0;
      cai_cli_options_mark_owner(options,
                                 offsetof(cai_cli_options, network_tools));
      continue;
    }
    if (strcmp(flag, "--disable-event-stream-listener") == 0 ||
        strcmp(flag, "--no-disable-event-stream-listener") == 0) {
      options->disable_event_stream_listener =
          strcmp(flag, "--disable-event-stream-listener") == 0;
      cai_cli_options_mark_owner(
          options, offsetof(cai_cli_options, disable_event_stream_listener));
      continue;
    }
    if (strcmp(flag, "--disable-tui-shell") == 0 ||
        strcmp(flag, "--no-disable-tui-shell") == 0) {
      options->disable_tui_shell = strcmp(flag, "--disable-tui-shell") == 0;
      cai_cli_options_mark_owner(options,
                                 offsetof(cai_cli_options, disable_tui_shell));
      continue;
    }
    if (strcmp(flag, "--browser-shell") == 0 ||
        strcmp(flag, "--no-browser-shell") == 0) {
      options->browser_shell = strcmp(flag, "--browser-shell") == 0;
      cai_cli_options_mark_owner(options,
                                 offsetof(cai_cli_options, browser_shell));
      continue;
    }
    if (strcmp(flag, "--image-max-bytes") == 0) {
      char *end;
      if (++i >= argc || argv[i][0] < '0' || argv[i][0] > '9') {
        cai_cli_option_error(options,
                             "--image-max-bytes requires 0..2147483647");
        return -1;
      }
      errno = 0;
      options->image_max_bytes = strtoll(argv[i], &end, 10);
      if (errno != 0 || *end != '\0' || options->image_max_bytes > INT_MAX) {
        cai_cli_option_error(options,
                             "--image-max-bytes requires 0..2147483647");
        return -1;
      }
      cai_cli_options_mark_owner(options,
                                 offsetof(cai_cli_options, image_max_bytes));
      continue;
    }
    if (strcmp(flag, "--type-settings") == 0 ||
        strcmp(flag, "--remote-type-settings") == 0) {
      cai_cli_typing selected;
      if (++i >= argc || !cai_cli_typing_parse(argv[i], &selected)) {
        cai_cli_option_error(options, "%s requires " CAI_CLI_TYPING_FORMAT,
                             flag);
        return -1;
      }
      if (strcmp(flag, "--type-settings") == 0)
        options->type_settings = argv[i];
      else {
        options->remote_type_settings = argv[i];
        cai_cli_options_mark_owner(
            options, offsetof(cai_cli_options, remote_type_settings));
      }
      continue;
    }
    if (strcmp(flag, "--prompt-listener") == 0 ||
        strcmp(flag, "--prompt-advertise") == 0 ||
        strcmp(flag, "--proto") == 0) {
      if (++i >= argc) {
        cai_cli_option_error(options, "%s requires a value", flag);
        return -1;
      }
      if (strcmp(flag, "--proto") == 0) {
        if (strcmp(argv[i], "tcpv4") && strcmp(argv[i], "tcpv6")) {
          cai_cli_option_error(options, "--proto requires tcpv4 or tcpv6");
          return -1;
        }
        options->proto = argv[i];
      } else {
        if (strcmp(flag, "--prompt-listener") == 0)
          options->prompt_listener = argv[i];
        else
          options->prompt_advertise = argv[i];
        options->prompt_listener_explicit = 1;
      }
      continue;
    }
    if (strcmp(flag, "uncommitted") == 0 &&
        (options->review || options->review_and_fix) &&
        !options->review_uncommitted) {
      options->review_uncommitted = 1;
      continue;
    }
    if (strcmp(flag, "--no-config") == 0) {
      options->no_config = 1;
      options->owner_explicit[CAI_CLI_OWNER_config_file] = 1U;
      continue;
    }
    if (strcmp(flag, "--headless") == 0 || strcmp(flag, "-x") == 0) {
      options->headless = 1;
      continue;
    }
    if (strcmp(flag, "--terminate-headless") == 0 || strcmp(flag, "-X") == 0) {
      options->terminate_headless = 1;
      continue;
    }
    if (strcmp(flag, "--all") == 0) {
      options->all = 1;
      continue;
    }
    if (strcmp(flag, "--persist") == 0 || strcmp(flag, "--no-persist") == 0) {
      options->server_persist = strcmp(flag, "--persist") == 0;
      options->owner_explicit[CAI_CLI_OWNER_server_persist] = 1U;
      continue;
    }
    if (strcmp(flag, "--yes") == 0 || strcmp(flag, "--force") == 0 ||
        strcmp(flag, "-f") == 0) {
      options->force = 1;
      continue;
    }
    if (strcmp(flag, "--insecure") == 0 || strcmp(flag, "-k") == 0 ||
        strcmp(flag, "--no-insecure") == 0) {
      options->insecure = strcmp(flag, "--no-insecure") != 0;
      options->insecure_transport = options->insecure;
      options->owner_explicit[CAI_CLI_OWNER_insecure] = 1U;
      continue;
    }
    if (strcmp(flag, "--temp") == 0) {
      options->temporary = 1;
      continue;
    }
    if (strcmp(flag, "--no-temp") == 0) {
      options->temporary = 0;
      continue;
    }
    if (strcmp(flag, "--utc") == 0 || strcmp(flag, "--no-utc") == 0) {
      options->utc = strcmp(flag, "--utc") == 0;
      continue;
    }
    if (strcmp(flag, "--no-banner") == 0 || strcmp(flag, "--banner") == 0) {
      options->no_banner = strcmp(flag, "--no-banner") == 0;
      continue;
    }
    if (strcmp(flag, "--chart-instructions") == 0 ||
        strcmp(flag, "--no-chart-instructions") == 0) {
      options->disable_chart_instructions =
          strcmp(flag, "--no-chart-instructions") == 0;
      cai_cli_options_mark_owner(
          options, offsetof(cai_cli_options, disable_chart_instructions));
      continue;
    }
    if (strcmp(flag, "--prefer-native-pager") == 0 ||
        strcmp(flag, "--no-prefer-native-pager") == 0) {
      options->prefer_native_pager = strcmp(flag, "--prefer-native-pager") == 0;
      continue;
    }
    if (strcmp(flag, "--plugins") == 0 || strcmp(flag, "--no-plugins") == 0) {
      options->plugins = strcmp(flag, "--plugins") == 0;
      options->owner_explicit[CAI_CLI_OWNER_plugins] = 1U;
      continue;
    }
    if (strcmp(flag, "--chrome") == 0) {
      options->chrome = 1;
      options->owner_explicit[CAI_CLI_OWNER_chrome] = 1U;
      options->chrome_explicit = 1;
      continue;
    }
    if (strcmp(flag, "--no-chrome") == 0) {
      options->chrome = 0;
      options->owner_explicit[CAI_CLI_OWNER_chrome] = 1U;
      options->chrome_explicit = 1;
      continue;
    }
    if (strcmp(flag, "-y") == 0)
      flag = "--yolo";
    if (strncmp(flag, "--", 2U) == 0) {
      static const char *const names[] = {"web-search",
                                          "todo",
                                          "searxng",
                                          "revgeo",
                                          "read-file",
                                          "list-files",
                                          "apply-patch",
                                          "view-image",
                                          "goals",
                                          "skills",
                                          "terminal",
                                          "image-generation",
                                          "review-subagent",
                                          "codex-agents-md",
                                          "mcp",
                                          "reasoning-tool",
                                          "subagent-steering",
                                          "yolo",
                                          "capacity-retry",
                                          "review-and-fix-tool",
                                          "foreground"};
      int *values[21];
      size_t k;
      int enabled = strncmp(flag, "--no-", 5U) != 0;
      const char *name = flag + (enabled ? 2U : 5U);
      values[0] = &options->web_search;
      values[1] = &options->todo;
      values[2] = &options->searxng;
      values[3] = &options->revgeo;
      values[4] = &options->read_file;
      values[5] = &options->list_files;
      values[6] = &options->apply_patch;
      values[7] = &options->view_image;
      values[8] = &options->goals;
      values[9] = &options->skills;
      values[10] = &options->terminal;
      values[11] = &options->image_generation;
      values[12] = &options->review_subagent;
      values[13] = &options->codex_agents_md;
      values[14] = &options->mcp;
      values[15] = &options->reasoning_tool;
      values[16] = &options->subagent_steering;
      values[18] = &options->capacity_retry;
      values[17] = &options->yolo;
      values[19] = &options->review_and_fix_tool;
      values[20] = &options->foreground;
      for (k = 0U; k < sizeof(names) / sizeof(names[0]); k++)
        if (strncmp(flag, "--", 2U) == 0 && strcmp(name, names[k]) == 0) {
          *values[k] = enabled;
          if (values[k] == &options->yolo)
            options->control_explicit |= CAI_CLI_CONTROL_YOLO;
          if (values[k] == &options->foreground)
            options->control_explicit |= CAI_CLI_CONTROL_YIELD;
          if (values[k] == &options->reasoning_tool)
            options->control_explicit |= CAI_CLI_CONTROL_REASONING_TOOL;
          cai_cli_options_mark_owner(
              options,
              (size_t)((unsigned char *)values[k] - (unsigned char *)options));
          break;
        }
      if (k != sizeof(names) / sizeof(names[0]))
        continue;
    }
    if (strcmp(flag, "--chrome-setup") == 0) {
      options->chrome_setup = 1;
      continue;
    }
    if (strcmp(flag, "--disable-compression") == 0 ||
        strcmp(flag, "--no-disable-compression") == 0) {
      options->disable_compression = strcmp(flag, "--disable-compression") == 0;
      options->owner_explicit[CAI_CLI_OWNER_disable_compression] = 1U;
      continue;
    }
    if (strcmp(flag, "--context") == 0 || strcmp(flag, "--no-context") == 0) {
      options->context = strcmp(flag, "--context") == 0;
      options->owner_explicit[CAI_CLI_OWNER_context] = 1U;
      continue;
    }
    if (strcmp(flag, "--messaging") == 0 ||
        strcmp(flag, "--no-messaging") == 0) {
      options->messaging = strcmp(flag, "--messaging") == 0;
      options->owner_explicit[CAI_CLI_OWNER_messaging] = 1U;
      continue;
    }
    if (strcmp(flag, "--autoqueue") == 0 ||
        strcmp(flag, "--no-autoqueue") == 0) {
      options->enable_auto_enqueue = strcmp(flag, "--autoqueue") == 0;
      options->control_explicit |= CAI_CLI_CONTROL_AUTOQUEUE;
      continue;
    }
    if (strcmp(flag, "--conversation-retention-days") == 0) {
      char *end;
      long number;
      if (++i >= argc) {
        cai_cli_option_error(options, "%s requires a nonnegative day count",
                             flag);
        return -1;
      }
      errno = 0;
      number = strtol(argv[i], &end, 10);
      if (errno != 0 || end == argv[i] || *end != '\0' || number < 0L ||
          number > LONG_MAX / 86400L) {
        cai_cli_option_error(options, "%s requires days in 0..%ld", flag,
                             LONG_MAX / 86400L);
        return -1;
      }
      options->conversation_retention_days = number;
      options->control_explicit |= CAI_CLI_CONTROL_RETENTION;
      continue;
    }
    if (strcmp(flag, "--prompt-history-limit") == 0) {
      char *end;
      long number;
      if (++i >= argc) {
        cai_cli_option_error(options, "%s requires a nonnegative count", flag);
        return -1;
      }
      errno = 0;
      number = strtol(argv[i], &end, 10);
      if (errno != 0 || end == argv[i] || *end != '\0' || number < 0L ||
          number > INT_MAX) {
        cai_cli_option_error(
            options, "%s requires a nonnegative count up to %d", flag, INT_MAX);
        return -1;
      }
      options->prompt_history_limit = (int)number;
      options->control_explicit |= CAI_CLI_CONTROL_HISTORY;
      continue;
    }
    if (strcmp(flag, "--replay-turns") == 0) {
      char *end;
      long number;
      if (++i >= argc) {
        cai_cli_option_error(options, "%s requires -1, 0 or a positive count",
                             flag);
        return -1;
      }
      errno = 0;
      number = strtol(argv[i], &end, 10);
      if (errno != 0 || end == argv[i] || *end != '\0' || number < -1L) {
        cai_cli_option_error(options, "%s requires -1, 0 or a positive count",
                             flag);
        return -1;
      }
      options->replay_turns = number;
      continue;
    }
    if (strcmp(flag, "--message-delay-seconds") == 0) {
      char *end;
      long delay;
      if (++i >= argc) {
        cai_cli_option_error(options, "%s requires nonnegative seconds", flag);
        return -1;
      }
      errno = 0;
      delay = strtol(argv[i], &end, 10);
      if (errno != 0 || end == argv[i] || *end != '\0' || delay < 0L) {
        cai_cli_option_error(options, "%s requires nonnegative seconds", flag);
        return -1;
      }
      options->message_delay_seconds = delay;
      cai_cli_options_mark_owner(
          options, offsetof(cai_cli_options, message_delay_seconds));
      continue;
    }
    if (strcmp(flag, "--message-ack-timeout-ms") == 0) {
      char *end;
      long timeout;
      if (++i >= argc) {
        cai_cli_option_error(options, "%s requires milliseconds (1..86400000)",
                             flag);
        return -1;
      }
      errno = 0;
      timeout = strtol(argv[i], &end, 10);
      if (errno != 0 || *end != '\0' || timeout <= 0 || timeout > 86400000L) {
        cai_cli_option_error(options, "%s requires milliseconds (1..86400000)",
                             flag);
        return -1;
      }
      options->message_ack_timeout_ms = timeout;
      cai_cli_options_mark_owner(
          options, offsetof(cai_cli_options, message_ack_timeout_ms));
      continue;
    }
    if (strcmp(flag, "--chrome-remove") == 0) {
      options->chrome_remove = 1;
      continue;
    }

    if (flag[0] == '-' && flag[1] != '\0' && flag[1] != '-' &&
        flag[2] != '\0' && strcmp(flag, "-vv") != 0) {
      for (j = 1U; flag[j] != '\0'; j++) {
        if (flag[j] == 'N')
          options->new_session = 1;
        else if (flag[j] == 'n')
          options->non_interactive = 1;
        else if (flag[j] == 'v')
          options->verbosity++;
        else if (flag[j] == 'l')
          options->list = 1;
        else if (flag[j] == 'L')
          options->list_all = 1;
        else if (flag[j] == 'k') {
          options->insecure = 1;
          options->insecure_transport = 1;
          options->owner_explicit[CAI_CLI_OWNER_insecure] = 1U;
        } else if (flag[j] == 'y') {
          options->yolo = 1;
          options->control_explicit |= CAI_CLI_CONTROL_YOLO;
        } else if (flag[j] == 'f')
          options->force = 1;
        else if (flag[j] == 'x')
          options->headless = 1;
        else if (flag[j] == 'X')
          options->terminate_headless = 1;
        else if (flag[j + 1U] == '\0' &&
                 cai_cli_short_value_option(flag) != 0) {
          short_flag[0] = '-';
          short_flag[1] = flag[j];
          short_flag[2] = '\0';
          flag = short_flag;
          break;
        } else {
          cai_cli_option_error(options, "invalid short option group: %s\n",
                               argv[i]);
          return -1;
        }
      }
      if (flag != short_flag)
        continue;
    }
    if (strcmp(flag, "--web") == 0 || strcmp(flag, "-w") == 0) {
      long port = 0L;
      if (i + 1 < argc && argv[i + 1][0] != '-') {
        char *end;
        value = argv[++i];
        errno = 0;
        port = strtol(value, &end, 10);
        if (value[0] < '0' || value[0] > '9' || errno || *end ||
            port > 65535L) {
          cai_cli_option_error(options, "%s requires 0..65535", flag);
          return -1;
        }
      }
      options->web = 1;
      options->web_port = (unsigned short)port;
      continue;
    }
    if (strcmp(flag, "-h") == 0 || strcmp(flag, "--help") == 0) {
      options->help = 1;
      return 0;
    }
    if (strcmp(flag, "--version") == 0) {
      options->version = 1;
      return 0;
    }
    if (strcmp(flag, "--list-themes") == 0) {
      options->list_themes = 1;
      return 0;
    }
    if (strcmp(flag, "--dump-config") == 0) {
      options->dump_config = 1;
      if (i + 1 < argc && argv[i + 1][0] != '-')
        options->dump_config_file = argv[++i];
      continue;
    }
    if (strcmp(flag, "--build") == 0 || strcmp(flag, "--make") == 0 ||
        strcmp(flag, "--dump-agents") == 0 ||
        strcmp(flag, "--dump-system-prompts") == 0) {
      const char *directory = ".";
      if (strcmp(flag, "--dump-agents") == 0)
        directory = "agents";
      if (strcmp(flag, "--dump-system-prompts") == 0)
        directory = "prompts";
      if (i + 1 < argc && argv[i + 1][0] != '-')
        directory = argv[++i];
      if (strcmp(flag, "--build") == 0)
        options->agent_build = directory;
      else if (strcmp(flag, "--make") == 0)
        options->agent_make = directory;
      else if (strcmp(flag, "--dump-system-prompts") == 0)
        options->dump_system_prompts = directory;
      else
        options->agent_dump_all = directory;
      continue;
    }
    if (strcmp(flag, "--include-credentials") == 0) {
      options->include_credentials = 1;
      continue;
    }
    if (strcmp(flag, "-N") == 0 || strcmp(flag, "--new") == 0) {
      options->new_session = 1;
      continue;
    }
    if (strcmp(flag, "-n") == 0 || strcmp(flag, "--non-interactive") == 0) {
      options->non_interactive = 1;
      continue;
    }
    if (strcmp(flag, "--review") == 0) {
      options->review = 1;
      continue;
    }
    if (strcmp(flag, "--review-and-fix") == 0) {
      options->review_and_fix = 1;
      options->new_session = 1;
      options->non_interactive = 1;
      continue;
    }
    if (strcmp(flag, "--login") == 0) {
      options->login = 1;
      continue;
    }
    if (strcmp(flag, "--export-login") == 0) {
      options->export_login = 1;
      continue;
    }
    if (strcmp(flag, "-l") == 0 || strcmp(flag, "--list") == 0) {
      options->list = 1;
      continue;
    }
    if (strcmp(flag, "-L") == 0 || strcmp(flag, "--list-all") == 0) {
      options->list_all = 1;
      continue;
    }
    if ((strcmp(flag, "--resume") == 0 || strcmp(flag, "-R") == 0) &&
        (i + 1 >= argc || argv[i + 1][0] == '-')) {
      options->resume_list = 1;
      continue;
    }
    if ((strcmp(flag, "--delete") == 0 || strcmp(flag, "-D") == 0) &&
        (i + 1 >= argc || argv[i + 1][0] == '-')) {
      options->delete_list = 1;
      continue;
    }
    if (strcmp(flag, "--no-shell-context") == 0) {
      options->shell_context = 0;
      options->control_explicit |= CAI_CLI_CONTROL_SHELL_CONTEXT;
      continue;
    }
    if (strcmp(flag, "--theme-offset") == 0 ||
        strcmp(flag, "--subagent-theme-offset") == 0 ||
        strcmp(flag, "--review-theme-offset") == 0) {
      char *end;
      long long offset;
      if (++i >= argc) {
        cai_cli_option_error(options, "%s requires a signed integer", flag);
        return -1;
      }
      errno = 0;
      offset = strtoll(argv[i], &end, 10);
      if (errno != 0 || end == argv[i] || *end != '\0') {
        cai_cli_option_error(options, "%s requires a signed integer", flag);
        return -1;
      }
      if (strcmp(flag, "--theme-offset") == 0)
        options->theme_offset = offset;
      else if (strcmp(flag, "--subagent-theme-offset") == 0)
        options->subagent_theme_offset = offset;
      else
        options->review_theme_offset = offset;
      continue;
    }
    if (strcmp(flag, "--terminal-network") == 0) {
      if (++i >= argc ||
          (strcmp(argv[i], "off") != 0 && strcmp(argv[i], "full") != 0)) {
        cai_cli_option_error(options, "%s requires off or full", flag);
        return -1;
      }
      options->terminal_allow_network = strcmp(argv[i], "full") == 0;
      cai_cli_options_mark_owner(
          options, offsetof(cai_cli_options, terminal_allow_network));
      continue;
    }
    if (strcmp(flag, "--background") == 0 ||
        strcmp(flag, "--no-background") == 0) {
      int foreground = strcmp(flag, "--no-background") == 0;
      if (!foreground && options->foreground)
        options->yield_time_ms = CAI_TERMINAL_DEFAULT_YIELD_TIME_MS;
      options->foreground = foreground;
      options->control_explicit |= CAI_CLI_CONTROL_YIELD;
      continue;
    }
    if (strcmp(flag, "--yield-time-ms") == 0) {
      char *end;
      long interval;
      if (++i >= argc || argv[i][0] < '0' || argv[i][0] > '9') {
        cai_cli_option_error(options, "%s requires 0..30000 milliseconds",
                             flag);
        return -1;
      }
      errno = 0;
      interval = strtol(argv[i], &end, 10);
      if (errno != 0 || *end != '\0' || interval < 0L || interval > 30000L) {
        cai_cli_option_error(options, "invalid value for %s", flag);
        return -1;
      }
      options->foreground = interval == 0L;
      options->control_explicit |= CAI_CLI_CONTROL_YIELD;
      options->yield_time_ms =
          interval != 0L ? interval : CAI_TERMINAL_DEFAULT_YIELD_TIME_MS;
      continue;
    }
    if (strcmp(flag, "--shell-context") == 0) {
      options->shell_context = 1;
      options->control_explicit |= CAI_CLI_CONTROL_SHELL_CONTEXT;
      continue;
    }
    if (strcmp(flag, "--shell-context-max-lines") == 0 ||
        strcmp(flag, "--shell-context-max-bytes") == 0) {
      unsigned long number;
      char *end;
      int lines = strcmp(flag, "--shell-context-max-lines") == 0;
      if (++i >= argc || argv[i][0] < '0' || argv[i][0] > '9') {
        cai_cli_option_error(options, "%s requires a positive integer", flag);
        return -1;
      }
      errno = 0;
      number = strtoul(argv[i], &end, 10);
      if (errno != 0 || *end != '\0' || number > (size_t)-1 ||
          number < (lines ? 1U : 4U)) {
        cai_cli_option_error(options, "invalid value for %s", flag);
        return -1;
      }
      if (lines)
        options->shell_context_max_lines = (size_t)number;
      else
        options->shell_context_max_bytes = (size_t)number;
      cai_cli_options_mark_owner(
          options, lines ? offsetof(cai_cli_options, shell_context_max_lines)
                         : offsetof(cai_cli_options, shell_context_max_bytes));
      continue;
    }
    if (strcmp(flag, "-v") == 0 || strcmp(flag, "--verbose") == 0) {
      options->verbosity++;
      continue;
    }
    if (strcmp(flag, "-vv") == 0) {
      options->verbosity += 2;
      continue;
    }
    field = NULL;
    if (strcmp(flag, "--event-multicast-base") == 0)
      field = &options->event_multicast_base;
    if (strcmp(flag, "--ip-multicast-if") == 0)
      field = &options->ip_multicast_if;
    if (strcmp(flag, "-s") == 0 || strcmp(flag, "--server") == 0)
      field = &options->server;
    if (strcmp(flag, "-i") == 0 || strcmp(flag, "--instruction") == 0) {
      if (++i >= argc || argv[i][0] == '\0') {
        cai_cli_option_error(options, "%s requires a value\n", flag);
        return -1;
      }
      if (instruction != NULL &&
          options->instruction_count == instruction_index)
        *instruction = argv[i];
      options->instruction_count++;
      continue;
    }
    if (strcmp(flag, "-t") == 0 || strcmp(flag, "--theme") == 0)
      field = &options->theme;
    if (strcmp(flag, "--status-fields") == 0)
      field = &options->status_fields;
    else if (strcmp(flag, "--resume") == 0 || strcmp(flag, "-R") == 0)
      field = &options->resume_id;
    else if (strcmp(flag, "--delete") == 0 || strcmp(flag, "-D") == 0)
      field = &options->delete_id;
    else if (strcmp(flag, "--export") == 0)
      field = &options->export_id;
    else if (strcmp(flag, "--export-out") == 0)
      field = &options->export_out;
    else if (strcmp(flag, "--export-dir") == 0)
      field = &options->export_dir;
    else if (strcmp(flag, "--state-dir") == 0)
      field = &options->state_dir;
    else if (strcmp(flag, "--home") == 0)
      field = &options->home_dir;
    else if (strcmp(flag, "--runtime-dir") == 0)
      field = &options->runtime_dir;
    else if (strcmp(flag, "--workspace-name") == 0)
      field = &options->workspace_name;
    else if (strcmp(flag, "--cache-dir") == 0)
      field = &options->cache_dir;
    else if (strcmp(flag, "--data-dir") == 0)
      field = &options->data_dir;
    else if (strcmp(flag, "--clipboard-dir") == 0)
      field = &options->clipboard_dir;
    else if (strcmp(flag, "--log-dir") == 0)
      field = &options->log_dir;
    else if (strcmp(flag, "--pouch-key-file") == 0)
      field = &options->pouch_key_file;
    else if (strcmp(flag, "--namespace-prefix") == 0)
      field = &options->namespace_prefix;
    else if (strcmp(flag, "--sessions-namespace") == 0)
      field = &options->sessions_namespace;
    else if (strcmp(flag, "--scopes-namespace") == 0)
      field = &options->scopes_namespace;
    else if (strcmp(flag, "--todo-namespace") == 0)
      field = &options->todo_namespace;
    else if (strcmp(flag, "--messages-namespace") == 0)
      field = &options->messages_namespace;
    else if (strcmp(flag, "--queue-prefix") == 0)
      field = &options->queue_prefix;
    else if (strcmp(flag, "--import") == 0)
      field = &options->import_file;
    else if (strcmp(flag, "--import-login") == 0)
      field = &options->import_login;
    else if (strcmp(flag, "--lockd") == 0)
      field = &options->lockd;
    else if (strcmp(flag, "--agents-store") == 0)
      field = &options->agents_store;
    else if (strcmp(flag, "--use") == 0 || strcmp(flag, "-u") == 0)
      field = &options->agent_use;
    else if (strcmp(flag, "--dump-agent") == 0)
      field = &options->agent_dump;
    else if (strcmp(flag, "--edit-agent") == 0)
      field = &options->agent_edit;
    else if (strcmp(flag, "--from-auth-json") == 0)
      field = &options->agent_auth_import;
    else if (strcmp(flag, "--sessions-store") == 0)
      field = &options->sessions_store;
    else if (strcmp(flag, "--messaging-store") == 0)
      field = &options->messaging_store;
    else if (strcmp(flag, "--context-store") == 0)
      field = &options->context_store;
    else if (strcmp(flag, "--context-namespace") == 0)
      field = &options->context_namespace;
    else if (strcmp(flag, "--context-export") == 0)
      field = &options->context_export;
    else if (strcmp(flag, "--lockd-client-pem") == 0)
      field = &options->lockd_client_pem;
    else if (strcmp(flag, "-g") == 0 || strcmp(flag, "--goal") == 0)
      field = &options->goal;
    else if (strcmp(flag, "--base") == 0)
      field = &options->base;
    else if (strcmp(flag, "-o") == 0 || strcmp(flag, "--out") == 0)
      field = &options->out;
    else if (strcmp(flag, "-T") == 0 || strcmp(flag, "--output-type") == 0)
      field = &options->output_type;
    else if (strcmp(flag, "--tool-output") == 0)
      field = &options->tool_output;
    else if (strcmp(flag, "--todo-layout") == 0)
      field = &options->todo_layout;
    else if (strcmp(flag, "-p") == 0 || strcmp(flag, "--provider") == 0)
      field = &options->provider;
    else if (strcmp(flag, "--chrome-socket") == 0) {
      field = &options->chrome_socket;
      options->chrome = 1;
      options->chrome_explicit = 1;
      options->owner_explicit[CAI_CLI_OWNER_chrome] = 1U;
    } else if (strcmp(flag, "--searxng-url") == 0)
      field = &options->searxng_url;
    else if (strcmp(flag, "--revgeo-url") == 0)
      field = &options->revgeo_url;
    else if (strcmp(flag, "--chrome-manifest") == 0)
      field = &options->chrome_manifest;
    else if (strcmp(flag, "--endpoint") == 0)
      field = &options->endpoint;
    else if (strcmp(flag, "--api-key-env") == 0)
      field = &options->api_key_env;
    else if (strcmp(flag, "--model-metadata") == 0)
      field = &options->model_metadata;
    else if (strcmp(flag, "-C") == 0 || strcmp(flag, "--directory") == 0)
      field = &options->directory;
    else if (strcmp(flag, "-a") == 0 || strcmp(flag, "--auth-json") == 0)
      field = &options->auth_json;
    else if (strcmp(flag, "-m") == 0 || strcmp(flag, "--model") == 0)
      field = &options->model;
    else if (strcmp(flag, "-r") == 0 || strcmp(flag, "--reasoning-effort") == 0)
      field = &options->reasoning_effort;
    else if (strcmp(flag, "--reasoning-summary") == 0)
      field = &options->reasoning_summary;
    else if (strcmp(flag, "--normal-reasoning-effort") == 0)
      field = &options->normal_reasoning_effort;
    else if (strcmp(flag, "--high-reasoning-effort") == 0)
      field = &options->high_reasoning_effort;
    else if (strcmp(flag, "--service-tier") == 0)
      field = &options->service_tier;
    else if (strcmp(flag, "--message-queue") == 0)
      field = &options->message_queue;
    else if (strcmp(flag, "--queue") == 0 || strcmp(flag, "-q") == 0)
      field = &options->send_queue;
    else if (strcmp(flag, "--message") == 0 || strcmp(flag, "-M") == 0)
      field = &options->message;
    else if (strcmp(flag, "--board") == 0) {
      field = &options->board;
      options->board_explicit = 1;
    } else if (strcmp(flag, "--review-model") == 0)
      field = &options->review_model;
    else if (strcmp(flag, "--review-reasoning-effort") == 0)
      field = &options->review_reasoning_effort;
    else if (strcmp(flag, "--review-reasoning-summary") == 0)
      field = &options->review_reasoning_summary;
    else if (strcmp(flag, "--agents-md") == 0)
      field = &options->agents_md;
    else if (strcmp(flag, "--config") == 0 || strcmp(flag, "-c") == 0)
      field = &options->config_file;
    else if (strcmp(flag, "--config-dir") == 0)
      field = &options->config_dir;
    else if (strcmp(flag, "--tools-dir") == 0)
      field = &options->tools_dir;
    else if (strcmp(flag, "--workspace-tools-dir") == 0)
      field = &options->workspace_tools_dir;
    else if (strcmp(flag, "--skills-dir") == 0)
      field = &options->skills_dir;
    else if (strcmp(flag, "--install-skill") == 0)
      field = &options->install_skill;
    else if (strcmp(flag, "--identity") == 0)
      field = &options->identity;
    else if (strcmp(flag, "-I") == 0 ||
             strcmp(flag, "--add-developer-instructions") == 0)
      field = &options->developer_instructions;
    else if (strcmp(flag, "-z") == 0 ||
             strcmp(flag, "--developer-instructions") == 0)
      field = &options->developer_instructions_override_file;
    else if (strcmp(flag, "-d") == 0 ||
             strcmp(flag, "--dump-developer-instructions") == 0)
      field = &options->dump_developer_instructions;
    if (field == NULL) {
      cai_cli_option_error(options, "unknown option: %s\n", flag);
      return -1;
    }
    if (++i >= argc || (argv[i][0] == '\0' && field != &options->export_out &&
                        field != &options->context_store &&
                        field != &options->context_namespace)) {
      if (field == &options->import_login)
        cai_cli_option_error(options, "--import-login requires PEMFILE or -");
      else
        cai_cli_option_error(options, "%s requires a value\n", flag);
      return -1;
    }
    value = argv[i];
    *field = value;
    cai_cli_options_mark_owner(
        options, (size_t)((unsigned char *)field - (unsigned char *)options));
    if ((field == &options->export_out || field == &options->context_store ||
         field == &options->context_namespace) &&
        value[0] == '\0')
      *field = NULL;
    if (field == &options->config_file)
      options->config_explicit = 1;
    if (field == &options->auth_json)
      options->auth_json_explicit = 1;
    if (field == &options->todo_layout && strcmp(value, "board") != 0 &&
        strcmp(value, "list") != 0) {
      cai_cli_option_error(options, "--todo-layout must be board or list");
      return -1;
    }
    if (field == &options->todo_layout)
      options->control_explicit |= CAI_CLI_CONTROL_TODO_LAYOUT;
    if (field == &options->tool_output && strcmp(value, "compact") != 0 &&
        strcmp(value, "full") != 0) {
      cai_cli_option_error(options, "--tool-output must be compact or full\n");
      return -1;
    }
    if (field == &options->model)
      options->model_explicit = 1;
    if (field == &options->provider)
      options->provider_explicit = 1;
    if (field == &options->reasoning_effort)
      options->reasoning_effort_explicit = 1;
    if (field == &options->reasoning_summary)
      options->reasoning_summary_explicit = 1;
    if (field == &options->service_tier)
      options->control_explicit |= CAI_CLI_CONTROL_TIER;
    if (field == &options->normal_reasoning_effort)
      options->control_explicit |= CAI_CLI_CONTROL_NORMAL_EFFORT;
    if (field == &options->high_reasoning_effort)
      options->control_explicit |= CAI_CLI_CONTROL_HIGH_EFFORT;
    if ((field == &options->reasoning_effort ||
         field == &options->normal_reasoning_effort ||
         field == &options->high_reasoning_effort ||
         field == &options->review_reasoning_effort) &&
        !cai_cli_one_of(value, efforts)) {
      cai_cli_option_error(options, "invalid reasoning effort: %s\n", value);
      return -1;
    }
    if ((field == &options->reasoning_summary ||
         field == &options->review_reasoning_summary) &&
        !cai_cli_one_of(value, summaries)) {
      cai_cli_option_error(options, "invalid reasoning summary: %s\n", value);
      return -1;
    }
  }
  return options->dump_config ? 0 : 1;
}

int cai_cli_read_options(int argc, char *const *argv,
                         const cai_cli_options *defaults,
                         cai_cli_options *options) {
  return cli_read_options(argc, argv, defaults, options, 0U, NULL);
}

int cai_cli_options_login_utility(const cai_cli_options *o) {
  return o->login || o->export_login || o->import_login;
}

int cai_cli_options_utility(const cai_cli_options *o) {
  return o->terminate_headless || o->chrome_setup || o->chrome_remove ||
         cai_cli_options_login_utility(o) || o->list || o->list_all ||
         o->resume_list || o->delete_list || o->delete_id != NULL ||
         o->export_id != NULL || o->import_file != NULL ||
         o->install_skill != NULL || o->context_export != NULL ||
         o->message != NULL || o->dump_developer_instructions != NULL ||
         o->agent_build != NULL || o->agent_make != NULL ||
         o->agent_dump != NULL || o->agent_dump_all != NULL ||
         o->agent_edit != NULL || o->dump_system_prompts != NULL;
}

int cai_cli_store_name_valid(const char *name) {
  return name != NULL && name[0] != '\0' && strlen(name) <= 64U &&
         strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123"
                      "456789_-") == strlen(name);
}

const char *cai_cli_provider_match(const char *name, size_t length) {
  static const char *const providers[] = {"siwc",       "chatgpt", "openai",
                                          "openrouter", "berget",  "custom"};
  size_t i;
  for (i = 0U; i < sizeof(providers) / sizeof(*providers); ++i)
    if (strlen(providers[i]) == length &&
        memcmp(providers[i], name, length) == 0)
      return providers[i];
  return NULL;
}

static int validate_options(cai_cli_options *options, int provider_resolved) {
  if (cai_cli_options_login_utility(options)) {
    const char *operation = options->export_login   ? "--export-login"
                            : options->import_login ? "--import-login"
                                                    : "--login";
    const char *conflict = NULL;
    if (options->review_and_fix)
      conflict = "--review-and-fix";
    else if (options->review)
      conflict = "--review";
    else if (options->new_session)
      conflict = "--new";
    else if (options->resume_id != NULL || options->resume_list)
      conflict = "--resume";
    else if (options->temporary)
      conflict = "--temp";
    else if (options->non_interactive)
      conflict = "--non-interactive";
    else if (options->goal != NULL)
      conflict = "--goal";
    else if (options->instruction_count != 0U)
      conflict = "--instruction";
    else if (options->auth_json_explicit && !options->export_login)
      conflict = "--auth-json";
    else if (options->dump_developer_instructions != NULL)
      conflict = "--dump-developer-instructions";
    else if (options->headless || options->server != NULL)
      conflict = options->headless ? "--headless" : "--server";
    if (conflict != NULL) {
      cai_cli_option_error(options, "%s cannot be combined with %s", operation,
                           conflict);
      return -1;
    }
  }
  if ((options->agent_build != NULL) + (options->agent_make != NULL) +
              (options->agent_dump != NULL) +
              (options->agent_dump_all != NULL) +
              (options->agent_edit != NULL) +
              (options->dump_system_prompts != NULL) >
          1 ||
      (options->agent_auth_import != NULL && options->agent_make == NULL) ||
      (options->include_credentials && options->agent_build == NULL &&
       options->agent_dump == NULL && options->agent_dump_all == NULL &&
       options->agent_edit == NULL)) {
    cai_cli_option_error(
        options,
        "select one agent package operation; login-state import requires "
        "--make "
        "and --include-credentials requires --build, --dump-agent(s), or "
        "--edit-agent");
    return -1;
  }
  if ((options->agent_build != NULL || options->agent_make != NULL ||
       options->agent_dump != NULL || options->agent_dump_all != NULL ||
       options->agent_edit != NULL || options->dump_system_prompts != NULL) &&
      (options->headless || options->terminate_headless ||
       options->server != NULL || options->temporary || options->review ||
       options->review_and_fix || options->instruction_count != 0U ||
       options->goal != NULL || options->list || options->list_all ||
       options->resume_list || options->resume_id != NULL ||
       options->new_session || options->delete_id != NULL ||
       options->delete_list || options->export_id != NULL ||
       options->import_file != NULL ||
       options->dump_developer_instructions != NULL ||
       options->context_export != NULL || options->install_skill != NULL ||
       cai_cli_options_login_utility(options) || options->message != NULL ||
       options->chrome_setup || options->chrome_remove)) {
    cai_cli_option_error(options, "agent package operations cannot be combined "
                                  "with runtime or other utility operations");
    return -1;
  }
  if (!cai_cli_store_name_valid(options->agents_store) ||
      !cai_cli_store_name_valid(options->sessions_store) ||
      !cai_cli_store_name_valid(options->messaging_store) ||
      (options->context_store != NULL &&
       !cai_cli_store_name_valid(options->context_store))) {
    cai_cli_option_error(options, "invalid store name");
    return -1;
  }
  if (options->prompt_listener_explicit &&
      (options->non_interactive || options->review || options->review_and_fix ||
       cai_cli_options_utility(options))) {
    cai_cli_option_error(
        options,
        "explicit prompt listener settings require a Softline frontend");
    return -1;
  }
  if (options->context_export != NULL &&
      (options->headless || options->terminate_headless ||
       options->server != NULL || options->temporary ||
       options->dump_developer_instructions != NULL)) {
    cai_cli_option_error(options,
                         "--context-export cannot be combined with server, "
                         "temporary or instruction-dump modes");
    return -1;
  }
  if (options->all && !options->terminate_headless && !options->list &&
      !options->list_all && !options->resume_list && !options->delete_list &&
      options->delete_id == NULL) {
    cai_cli_option_error(options,
                         "--all requires a session listing, --delete ID "
                         "or --terminate-headless");
    return -1;
  }
  if (options->all && options->list) {
    options->list_all = 1;
    options->list = 0;
  }
  if (options->terminate_headless &&
      (options->headless || options->server != NULL || options->temporary ||
       options->non_interactive || options->review || options->review_and_fix ||
       options->instruction_count || options->new_session ||
       options->goal != NULL || options->list || options->list_all ||
       options->resume_id != NULL || options->resume_list ||
       options->delete_id != NULL || options->delete_list || options->login ||
       options->chrome_setup || options->chrome_remove ||
       options->export_id != NULL || options->import_file != NULL ||
       options->install_skill != NULL || options->message != NULL ||
       options->dump_developer_instructions != NULL)) {
    cai_cli_option_error(options, "--terminate-headless cannot be combined "
                                  "with server, input or other utility modes");
    return -1;
  }
  if (options->identity != NULL &&
      !cai_agent_identity_valid(options->identity)) {
    cai_cli_option_error(
        options,
        "--identity permits ASCII letters, digits and ._-(), with single "
        "spaces between words and at least one letter or digit");
    return -1;
  }
  if (options->server != NULL &&
      (options->headless || options->temporary || options->list ||
       options->list_all || options->resume_list || options->delete_list ||
       options->delete_id != NULL || options->export_id != NULL ||
       options->import_file != NULL || options->login ||
       options->chrome_setup || options->chrome_remove ||
       options->install_skill != NULL || options->message != NULL)) {
    cai_cli_option_error(options,
                         "--server selects a workspace attachment; "
                         "it cannot be combined with server or utility modes");
    return -1;
  }
  if (options->dump_developer_instructions != NULL &&
      (options->headless || options->server != NULL || options->temporary)) {
    cai_cli_option_error(options,
                         "--dump-developer-instructions cannot be combined "
                         "with --headless, --server or --temp");
    return -1;
  }
  if (options->headless &&
      (options->non_interactive || options->review || options->review_and_fix ||
       options->list || options->list_all || options->resume_list ||
       options->delete_list || options->delete_id != NULL || options->login ||
       options->chrome_setup || options->chrome_remove ||
       options->export_id != NULL || options->import_file != NULL ||
       options->install_skill != NULL || options->message != NULL)) {
    cai_cli_option_error(options,
                         "--headless cannot be combined with batch, review "
                         "or utility modes");
    return -1;
  }
  if (options->web && !options->headless &&
      (options->temporary || options->non_interactive || options->review ||
       options->review_and_fix || cai_cli_options_utility(options))) {
    cai_cli_option_error(options, "--web requires the TUI or --headless");
    return -1;
  }
  if (options->export_out != NULL && options->export_id == NULL) {
    cai_cli_option_error(options, "--export-out requires --export ID");
    return -1;
  }
  if (options->temporary &&
      (options->resume_id != NULL || options->resume_list || options->list ||
       options->list_all || options->delete_id != NULL ||
       options->delete_list || options->login || options->chrome_setup ||
       options->chrome_remove || options->export_id != NULL ||
       options->import_file != NULL || options->install_skill != NULL ||
       options->message != NULL)) {
    cai_cli_option_error(options, "%s",
                         "--temp starts a new session; it cannot be "
                         "combined with resume or utility commands");
    return -1;
  }

  if ((options->send_queue != NULL) != (options->message != NULL) ||
      (options->message != NULL &&
       (options->message[0] == '\0' || options->send_queue[0] == '\0'))) {
    cai_cli_option_error(
        options, "--queue NAME and --message TEXT are required together");
    return -1;
  }
  if (options->config_explicit && options->no_config) {
    cai_cli_option_error(options,
                         "--config and --no-config are mutually exclusive");
    return -1;
  }
  if (options->chrome_manifest != NULL && !options->chrome_setup &&
      !options->chrome_remove) {
    cai_cli_option_error(
        options,
        "--chrome-manifest requires --chrome-setup or --chrome-remove");
    return -1;
  }
  if ((options->chrome_setup || options->chrome_remove) &&
      ((options->chrome_explicit && options->chrome) || options->new_session ||
       options->resume_id != NULL || options->review ||
       options->review_and_fix || options->goal != NULL ||
       options->instruction_count != 0U || options->non_interactive)) {
    cai_cli_option_error(
        options, "Chrome setup/removal cannot be combined with agent work");
    return -1;
  }
  if (options->review && options->chrome && options->chrome_explicit) {
    cai_cli_option_error(options,
                         "isolated --review does not support Chrome tools");
    return -1;
  }
  if ((options->list + options->list_all + options->resume_list +
       options->delete_list + (options->delete_id != NULL) + options->login +
       options->export_login + (options->import_login != NULL) +
       options->chrome_setup + options->chrome_remove +
       (options->export_id != NULL) + (options->import_file != NULL) +
       (options->install_skill != NULL) + (options->message != NULL) +
       (options->context_export != NULL)) > 1) {
    cai_cli_option_error(options, "%s",
                         "select only one of --list, --list-all, --resume "
                         "without ID, --delete, --login, --export-login, "
                         "--import-login, "
                         "--export, --context-export, --import, "
                         "--install-skill, or --message\n");
    return -1;
  }
  if ((options->list || options->list_all || options->resume_list ||
       options->delete_list || options->delete_id != NULL ||
       options->export_id != NULL || options->import_file != NULL ||
       options->install_skill != NULL || options->message != NULL ||
       options->context_export != NULL) &&
      (options->new_session || options->resume_id != NULL || options->review ||
       options->review_and_fix || options->goal != NULL ||
       options->instruction_count != 0U || options->non_interactive)) {
    cai_cli_option_error(
        options, "%s",
        "storage commands cannot be combined with session work\n");
    return -1;
  }
  if (options->lockd != NULL && strncmp(options->lockd, "pouch://", 8U) != 0 &&
      strncmp(options->lockd, "http://", 7U) != 0 &&
      strncmp(options->lockd, "https://", 8U) != 0) {
    cai_cli_option_error(
        options, "%s",
        "--lockd requires a pouch://, http://, or https:// endpoint\n");
    return -1;
  }
  if (options->new_session &&
      (options->resume_id != NULL || options->resume_list)) {
    cai_cli_option_error(options, "%s",
                         "--new and --resume cannot be combined\n");
    return -1;
  }
  if (options->review && options->review_and_fix) {
    cai_cli_option_error(options, "%s",
                         "--review and --review-and-fix cannot be combined\n");
    return -1;
  }
  if (options->review_uncommitted &&
      (options->base != NULL || options->instruction_count != 0U)) {
    cai_cli_option_error(options, "%s",
                         "uncommitted cannot be combined with --base or -i\n");
    return -1;
  }
  if (options->review &&
      (options->new_session || options->resume_id != NULL ||
       options->goal != NULL || options->instruction_count > 1U ||
       (options->base != NULL && options->instruction_count != 0U))) {
    cai_cli_option_error(
        options, "%s",
        "--review accepts one of --base or one -i, without session or "
        "goal flags\n");
    return -1;
  }
  if (options->review_and_fix &&
      (options->goal != NULL || options->instruction_count != 0U)) {
    cai_cli_option_error(options, "%s",
                         "--review-and-fix supplies its own goal and prompt\n");
    return -1;
  }
  if (options->review_and_fix && !options->review_subagent) {
    cai_cli_option_error(options, "%s",
                         "--review-and-fix requires the review subagent\n");
    return -1;
  }
  if (!options->goals && (options->goal != NULL || options->review_and_fix)) {
    cai_cli_option_error(options, "%s",
                         "--goal and --review-and-fix require goal tools; "
                         "enable --goals or [agent] goals=true\n");
    return -1;
  }
  if (options->base != NULL && !options->review && !options->review_and_fix) {
    cai_cli_option_error(options, "%s",
                         "--base requires --review or --review-and-fix\n");
    return -1;
  }
  if ((options->out != NULL || options->output_type != NULL) &&
      !options->review) {
    cai_cli_option_error(options, "%s",
                         "--out and --output-type require --review\n");
    return -1;
  }
  if (options->output_type != NULL &&
      strcmp(options->output_type, "markdown") != 0 &&
      strcmp(options->output_type, "json") != 0) {
    cai_cli_option_error(options, "%s",
                         "--output-type must be markdown or json\n");
    return -1;
  }
  if (options->output_type == NULL)
    options->output_type = "markdown";
  if (options->non_interactive && !options->review &&
      !options->review_and_fix && options->instruction_count == 0U &&
      options->goal == NULL) {
    cai_cli_option_error(
        options, "%s",
        "--non-interactive requires -i, --goal, or a review mode\n");
    return -1;
  }
  if (cai_cli_provider_match(options->provider, strlen(options->provider)) ==
      NULL) {
    cai_cli_option_error(options, "invalid provider: %s\n", options->provider);
    return -1;
  }
  if (!provider_resolved || cai_cli_options_login_utility(options) ||
      options->server != NULL || options->list || options->list_all ||
      options->resume_list || options->export_id != NULL ||
      options->import_file != NULL || options->install_skill != NULL ||
      options->message != NULL || options->context_export != NULL)
    return 1;
  return cai_cli_validate_provider(options);
}

int cai_cli_validate_options(cai_cli_options *options) {
  return validate_options(options, 1);
}

int cai_cli_validate_bootstrap_options(cai_cli_options *options) {
  return validate_options(options, 0);
}

int cai_cli_validate_provider(cai_cli_options *options) {
  if (strcmp(options->provider, "custom") == 0) {
    if (options->endpoint == NULL ||
        (!options->model_explicit && !options->model_configured)) {
      cai_cli_option_error(options, "%s",
                           "custom provider requires --endpoint and --model\n");
      return -1;
    }
    if (strncasecmp(options->endpoint, "https://", 8U) != 0 &&
        strncasecmp(options->endpoint, "http://", 7U) != 0 &&
        strncasecmp(options->endpoint, "wss://", 6U) != 0 &&
        strncasecmp(options->endpoint, "ws://", 5U) != 0) {
      cai_cli_option_error(
          options, "%s",
          "--endpoint requires http://, https://, ws://, or wss://\n");
      return -1;
    }
    if (options->api_key_env == NULL)
      options->api_key_env = options->default_api_key_env;
  } else if (options->endpoint != NULL || options->api_key_env != NULL) {
    cai_cli_option_error(
        options, "%s",
        "--endpoint and --api-key-env require --provider custom\n");
    return -1;
  }
  if (strcmp(options->provider, "openrouter") == 0 &&
      !options->model_explicit && !options->model_configured)
    options->model = CAI_OPENROUTER_MODEL_DEFAULT_RESPONSES;
  if (strcmp(options->provider, "berget") == 0 && !options->model_explicit &&
      !options->model_configured)
    options->model = "zai-org/GLM-5.3-Flash";
  return 1;
}

int cai_cli_parse_options(int argc, char *const *argv,
                          cai_cli_options *options) {
  int result = cai_cli_read_options(argc, argv, NULL, options);
  return result > 0 ? cai_cli_validate_options(options) : result;
}

const char *cai_cli_instruction_at(const cai_cli_options *options,
                                   size_t index) {
  cai_cli_options parsed;
  const char *instruction;

  if (options == NULL || options->argv == NULL)
    return NULL;
  return cli_read_options(options->argc, options->argv, NULL, &parsed, index,
                          &instruction) > 0
             ? instruction
             : NULL;
}
