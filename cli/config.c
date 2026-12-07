/** @file Capture and resolve application configuration without rendering or
 * installing environment/cwd state into the embedding process. */
#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700
#include "config.h"
#include "agents.h"
#include "app_internal.h"
#include "identity.h"
#include "status.h"
#include "stores.h"
#include "typing.h"
#include <cai/models.h>
#include <cai/version.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

typedef struct cli_field {
  const char *section, *key;
  size_t offset;
  cai_config_type type;
  unsigned int flags;
  const char *choices, *description;
} cli_field;
#define S(s, k, m, f, d)                                                       \
  {s, k, offsetof(cai_cli_options, m), CAI_CONFIG_STRING, f, NULL, d}
#define B(s, k, m, d)                                                          \
  {s, k, offsetof(cai_cli_options, m), CAI_CONFIG_BOOL, 0U, NULL, d}
static const cli_field fields[] = {
    S("agent", "name", source_agent_name, 0U,
      "Editable source-package name; empty uses the --make directory "
      "basename."),
    S("server", "event_multicast", event_multicast, 0U,
      "Empty disables publication; auto allocates a group; GROUP:PORT fixes "
      "it."),
    S("server", "event_multicast_base", event_multicast_base, 0U,
      "First automatic IPv4 group; default 239.193.89.1."),
    S("server", "ip_multicast_if", ip_multicast_if, 0U,
      "Multicast interface name or IPv4 address; empty uses routing."),
    {"server", "event_multicast_count",
     offsetof(cai_cli_options, event_multicast_count), CAI_CONFIG_INTEGER, 0U,
     NULL, "Automatic group pool size; default 254."},
    {"server", "event_multicast_port",
     offsetof(cai_cli_options, event_multicast_port), CAI_CONFIG_INTEGER, 0U,
     NULL, "Automatic multicast destination port; default 49189."},
    {"server", "ip_multicast_ttl", offsetof(cai_cli_options, ip_multicast_ttl),
     CAI_CONFIG_INTEGER, 0U, NULL, "Multicast hop limit; default 1."},
    B("server", "disable_multicast_loop", disable_multicast_loop,
      "Disable local multicast loopback; default false."),
    B("agent", "network_tools", network_tools,
      "Enable registry discovery and frontend TCP sends; default false."),
    B("agent", "disable_event_stream_listener", disable_event_stream_listener,
      "Disable on-demand multicast observation; default false."),
    B("agent", "disable_tui_shell", disable_tui_shell,
      "Disable terminal frontend shells on the workspace owner."),
    B("agent", "browser_shell", browser_shell,
      "Allow browser shells on the workspace owner; default false."),
    {"agent", "image_max_bytes", offsetof(cai_cli_options, image_max_bytes),
     CAI_CONFIG_INTEGER, 0U, NULL,
     "Clipboard image size limit. Zero selects 10 MiB."},
    S("ui", "prompt_listener", prompt_listener, 0U,
      "Frontend TCP prompt endpoint; empty disables it. Omitted host is "
      "loopback."),
    S("ui", "prompt_advertise", prompt_advertise, 0U,
      "Usable reply endpoint; empty uses a concrete listener bind address."),
    S("ui", "proto", proto, 0U, "TCP family: tcpv4 (default) or tcpv6."),
    S("ui", "type_settings", type_settings, 0U,
      "TUI typing profile " CAI_CLI_TYPING_FORMAT
      " (default " CAI_CLI_TYPING_DEFAULT ")."),
    S("server", "type_settings", remote_type_settings, 0U,
      "Browser typing profile " CAI_CLI_TYPING_FORMAT
      " (default " CAI_CLI_TYPING_DEFAULT ")."),
    S("agent", "developer_instructions_file", developer_instructions_file,
      CAI_CONFIG_PATH,
      "Literal base instructions file for ordinary agents; empty uses model "
      "defaults. Maximum 1 MiB."),
    B("agent", "disable_chart_instructions", disable_chart_instructions,
      "Omit the short libmdf chart guide from developer instructions. Default "
      "false; charts are suggested only on user request."),
    S("review", "developer_instructions_file", reviewer_instructions_file,
      CAI_CONFIG_PATH,
      "Literal base instructions file for reviewers; empty uses the built-in "
      "review rubric. Maximum 1 MiB."),
    S("agent", "initial_developer_instructions_file",
      developer_instructions_override_file, CAI_CONFIG_PATH,
      "Initial parent-only literal override, selected by -z; not inherited by "
      "children or session switches."),
    B("server", "persist", server_persist,
      "Keep a workspace owner after its last client leaves. Default false; "
      "--headless selects true unless explicitly overridden."),
    S("server", "workspace_name", workspace_name, 0U,
      "Optional unique workspace-server discovery name; empty uses path/ID "
      "only."),
    B("ui", "utc", utc,
      "Show DTG timestamps in UTC (Zulu); false uses local time. Default "
      "false."),
    B("ui", "no_banner", no_banner,
      "Suppress the application's interactive banner and introduction. "
      "Default false; attachment readiness is still shown."),
    B("ui", "prefer_native_pager", prefer_native_pager,
      "Use only libmdf for log paging, even when less is available. Default "
      "false tries less first. Help paging always renders Markdown in libmdf."),
    B("plugins", "enabled", plugins,
      "Enable explicit hot loading of tool.json packages; no filesystem "
      "polling."),
    S("plugins", "directory", tools_dir, CAI_CONFIG_PATH,
      "Global packages; empty uses data_dir/tools."),
    S("plugins", "workspace_directory", workspace_tools_dir, CAI_CONFIG_PATH,
      "Workspace packages; empty uses workspace/.program_name/tools."),
    S("paths", "home_dir", home_dir, CAI_CONFIG_PATH,
      "Unified application home; unset roots use its config, state, cache, "
      "data and run subdirectories. Individual paths take precedence. "
      "Use --home or the application-prefixed HOME variable to select it "
      "before config discovery; an INI value never reloads configuration."),
    S("paths", "state_dir", state_dir, CAI_CONFIG_PATH,
      "Private state root; empty uses home_dir/state, otherwise the "
      "application "
      "name under XDG_STATE_HOME."),
    S("paths", "cache_dir", cache_dir, CAI_CONFIG_PATH,
      "Private cache root; empty uses home_dir/cache, otherwise the "
      "application "
      "name under XDG_CACHE_HOME."),
    S("paths", "data_dir", data_dir, CAI_CONFIG_PATH,
      "Data root; empty uses home_dir/data, otherwise the application name "
      "under XDG_DATA_HOME."),
    S("paths", "runtime_dir", runtime_dir, CAI_CONFIG_PATH,
      "Runtime files; empty uses home_dir/run, then "
      "XDG_RUNTIME_DIR/program_name, "
      "otherwise cache_dir. Chrome sockets default to runtime_dir/chrome."),
    S("paths", "clipboard_dir", clipboard_dir, CAI_CONFIG_PATH,
      "Pasted images; empty uses cache_dir/clipboard."),
    S("paths", "log_dir", log_dir, CAI_CONFIG_PATH,
      "Interactive logs; empty uses cache_dir."),
    S("store.default", "key_file", pouch_key_file, CAI_CONFIG_PATH,
      "Encryption key; empty uses state_dir/pouch.key."),
    S("storage", "namespace_prefix", namespace_prefix, 0U,
      "Namespace prefix; empty uses program_name."),
    S("storage", "sessions_namespace", sessions_namespace, 0U,
      "Empty uses namespace_prefix.sessions."),
    {"storage", "conversation_retention_days",
     offsetof(cai_cli_options, conversation_retention_days), CAI_CONFIG_INTEGER,
     0U, NULL,
     "Whole session collection retention since last append, default 30 "
     "days; 0 disables expiry. Liblockdc maintenance performs deletion, not a "
     "CAI timer. "
     "Individual journal entries never expire separately."},
    S("storage", "scopes_namespace", scopes_namespace, 0U,
      "Empty uses namespace_prefix.scopes."),
    S("storage", "todo_namespace", todo_namespace, 0U,
      "Empty uses namespace_prefix.todo."),
    S("storage", "messages_namespace", messages_namespace, 0U,
      "Empty uses namespace_prefix.messages."),
    S("storage", "context_namespace", context_namespace, 0U,
      "Shared context namespace; empty uses namespace_prefix.context."),
    S("messaging", "queue_prefix", queue_prefix, 0U,
      "Single-component prefix for automatic queues; empty uses program_name."),
    S("agent", "service_tier", service_tier, 0U,
      "Provider service tier; empty restores saved routing. Explicit default "
      "requests normal routing; priority requests Fast. Use /tier list."),
    B("agent", "mcp", mcp, "Connect named [mcp.NAME] HTTP servers."),
    B("agent", "context", context,
      "Enable shared context tools. Default true; no implicit retrieval or "
      "expiry."),
    {"terminal", "yield_time_ms", offsetof(cai_cli_options, yield_time_ms),
     CAI_CONFIG_INTEGER, 0U, NULL,
     "Command yield interval, 0..30000 ms. Default 10000. Zero selects "
     "foreground mode: wait for exit or cancellation. /background restores "
     "the libcai default when yielding is disabled."},
    B("messaging", "enabled", messaging,
      "Listen for and send session messages on the shared Pouch backend."),
    S("messaging", "queue_name", message_queue, 0U,
      "Empty allocates queue_prefix.<directory-basename>, adding the fewest "
      "real "
      "ancestor components needed to distinguish registered workspaces. "
      "The actual hostname is a leading component. Assigned names persist. "
      "An explicit name overrides it. Newest app startup takes ownership of "
      "new deliveries; "
      "already delivered messages stay in their original session."),
    B("messaging", "enable_auto_enqueue", enable_auto_enqueue,
      "Automatically approve incoming TUI next-turn prompts; /autoqueue "
      "toggles "
      "this for the current session. Default false."),
    {"messaging", "ack_timeout_ms",
     offsetof(cai_cli_options, message_ack_timeout_ms), CAI_CONFIG_INTEGER, 0U,
     NULL,
     "Delivery ACK deadline in milliseconds, independent of human approval. "
     "Default 300000 (five minutes); range 1..86400000."},
    {"messaging", "delay_seconds",
     offsetof(cai_cli_options, message_delay_seconds), CAI_CONFIG_INTEGER, 0U,
     NULL,
     "Default outgoing message delay in seconds. Zero sends immediately; "
     "positive schedules without waiting for delivery ACK. Default 0."},
    S("paths", "directory", directory, CAI_CONFIG_PATH,
      "Empty uses the current working directory on each invocation; explicit "
      "-C wins."),
    S("paths", "auth_json", auth_json, CAI_CONFIG_PATH,
      "Explicit external ChatGPT auth file. Empty uses the selected agent's "
      "encrypted native credentials; external files are never "
      "auto-discovered."),
    S("paths", "agents_md", agents_md, CAI_CONFIG_PATH,
      "Global AGENTS.md; empty uses config_dir/AGENTS.md, loaded if it "
      "exists."),
    S("paths", "config_dir", config_dir, CAI_CONFIG_PATH,
      "Global instructions root; empty uses home_dir/config, otherwise "
      "${XDG_CONFIG_HOME:-$HOME/.config}/program_name. "
      "Path defaults shown here are resolved at generation; empty keeps "
      "automatic lookup."),
    S("paths", "skills_dir", skills_dir, CAI_CONFIG_PATH,
      "Global skills directory; empty uses config_dir/skills, loaded if it "
      "exists."),
    S("paths", "model_metadata", model_metadata, CAI_CONFIG_PATH,
      "Empty optionally loads config_dir/models.json; built-in/provider "
      "metadata "
      "still applies. An explicit file must exist."),
    S("paths", "export_dir", export_dir, CAI_CONFIG_PATH,
      "Export root; empty uses data_dir/exports."),
    S("store.default", "client_pem", lockd_client_pem, CAI_CONFIG_PATH,
      "Remote lockd mTLS client PEM; empty supplies no client certificate."),
    S("store.default", "endpoint", lockd, 0U,
      "Empty opens a pouch under "
      "state_dir/pouch; "
      "explicit values are lockd endpoint URLs."),
    S("storage", "sessions_store", sessions_store, 0U,
      "Named store for sessions. --temp uses its own private store."),
    S("storage", "agents_store", agents_store, 0U,
      "Named stored-agent repository; default default, independent of "
      "sessions."),
    B("storage", "disable_compression", disable_compression,
      "Disable streaming zlib compression for Pouch roots. Default false. "
      "Changing an existing root's mode converts it synchronously with "
      "exclusive writer ownership; contention warns and keeps the stored "
      "mode."),
    S("storage", "messaging_store", messaging_store, 0U,
      "Named messaging store; retained in --temp runs."),
    S("storage", "context_store", context_store, 0U,
      "Named context store; empty reuses the active session client. "
      "Context is temporary in --temp runs unless a named store is selected."),
    B("ui", "temporary", temporary,
      "Start in a unique cache workspace; histories are deleted on exit. "
      "Workspace deletion asks [y/N]. --yes/--force also deletes the "
      "workspace."),
    {"ui", "replay_turns", offsetof(cai_cli_options, replay_turns),
     CAI_CONFIG_INTEGER, CAI_CONFIG_SIGNED, NULL,
     "Console replay only: newest whole turns and standalone shell entries. "
     "Default 10; 0 hides replay; -1 shows all. Agent context is unchanged."},
    {"ui", "prompt_history_limit",
     offsetof(cai_cli_options, prompt_history_limit), CAI_CONFIG_INTEGER, 0U,
     NULL,
     "Newest prompt-history entries loaded for recall and retained by native "
     "count maintenance, default 200. Pruning is asynchronous; 0 disables "
     "recall and recording without deleting saved prompts."},
    B("ui", "shell_context", shell_context,
      "Share sanitized !COMMAND output; /shell and !sh always stay local."),
    S("ui", "theme", theme, 0U,
      "Softline theme alias or SOFTLINE:LIBMDF. Use --list-themes for names "
      "and default pairings. plain selects plain:ascii (non-colored "
      "Markdown)."),
    {"ui", "theme_offset", offsetof(cai_cli_options, theme_offset),
     CAI_CONFIG_INTEGER, CAI_CONFIG_SIGNED, NULL,
     "Parent libmdf theme rotation, default 0. Signed modulo usable themes; "
     "boring is excluded. Softline and ANSI policy are unchanged."},
    {"subagent", "theme_offset",
     offsetof(cai_cli_options, subagent_theme_offset), CAI_CONFIG_INTEGER,
     CAI_CONFIG_SIGNED, NULL,
     "Ordinary child libmdf rotation relative to the effective parent, default "
     "0."},
    {"review", "theme_offset", offsetof(cai_cli_options, review_theme_offset),
     CAI_CONFIG_INTEGER, CAI_CONFIG_SIGNED, NULL,
     "Reviewer libmdf rotation relative to the effective parent, default 1."},
    S("ui", "status_fields", status_fields, 0U,
      "Colon-separated fields: model, agent, ctx, dir, branch, weekly, crd, "
      "buf, yolo, goal, provider. default "
      "expands " CAI_CLI_STATUS_DEFAULT_FIELDS ". "
      "Aliases: context=ctx, directory/folder/workspace=dir, w=weekly, "
      "credits=crd. Duplicates keep their first position. Missing values and "
      "YOLO when disabled are hidden. buf appears when the backend reports "
      "safety buffering. branch is hidden without a Git branch. "
      "weekly includes short quota windows "
      "or the API cost estimate."),
    {"ui", "todo_layout", offsetof(cai_cli_options, todo_layout),
     CAI_CONFIG_STRING, 0U, "board|list",
     "Kanban presentation; board groups cards by column with titles capped at "
     "28 characters. List shows full titles. /todo layout changes this "
     "invocation only."},
    {"ui", "tool_output", offsetof(cai_cli_options, tool_output),
     CAI_CONFIG_STRING, 0U, "compact|full",
     "Tool previews; empty selects compact."}};
#undef S
#undef B
static const char *const agent_keys[] = {"model", "reasoning_effort",
                                         "reasoning_summary", "identity",
                                         "developer_instructions"};
static const size_t agent_offsets[] = {
    offsetof(cai_cli_options, model),
    offsetof(cai_cli_options, reasoning_effort),
    offsetof(cai_cli_options, reasoning_summary),
    offsetof(cai_cli_options, identity),
    offsetof(cai_cli_options, developer_instructions)};
static const char *const review_keys[] = {"model", "reasoning_effort",
                                          "reasoning_summary"};
static const size_t review_offsets[] = {
    offsetof(cai_cli_options, review_model),
    offsetof(cai_cli_options, review_reasoning_effort),
    offsetof(cai_cli_options, review_reasoning_summary)};

static int fail(cai_error *error, const char *path, const char *reason) {
  char message[1024];
  snprintf(message, sizeof(message), "%s: %s",
           path != NULL ? path : "configuration", reason);
  if (error != NULL) {
    cai_error_cleanup(error);
    error->code = CAI_ERR_INVALID;
    error->message = strdup(message);
  }
  return -1;
}
static int nomem(cai_error *error, const char *message) {
  (void)fail(error, NULL, message);
  if (error != NULL)
    error->code = CAI_ERR_NOMEM;
  return -1;
}
static int absolute_path(char *out, size_t size, const char *path,
                         const char *directory, const cai_config *cfg,
                         cai_error *error) {
  int n;
  if (directory == NULL && cfg != NULL)
    directory = cai_config_directory(cfg);
  if (path[0] == '~' && path[1] == '/') {
    const char *home =
        cfg != NULL ? cai_config_getenv(cfg, "HOME") : getenv("HOME");
    if (home == NULL || home[0] != '/')
      return fail(error, path, "set an absolute HOME to expand this path");
    n = snprintf(out, size, "%s/%s", home, path + 2U);
  } else if (path[0] == '/')
    n = snprintf(out, size, "%s", path);
  else {
    if (directory == NULL || directory[0] != '/')
      return fail(error, path, "an absolute workspace is required");
    n = snprintf(out, size, "%s/%s", directory, path);
  }
  return n < 0 || (size_t)n >= size
             ? fail(error, path, "application path is too long")
             : 1;
}
/* Store every derived value in the owned config: consumers never borrow a
 * temporary path and repeated application runs have no global identity. */
static int default_string(cai_config *cfg, const char *directory,
                          const char *section, const char *key,
                          const char *value, const char **target, int document,
                          int is_path, cai_error *error) {
  const char *resolved;
  char absolute[PATH_MAX];
  int rc;
  if (is_path) {
    if (value == NULL || value[0] == '\0')
      return fail(error, key, "path must not be empty");
    if (value[0] != '/') {
      if (absolute_path(absolute, sizeof(absolute), value, directory, cfg,
                        error) < 0)
        return -1;
      value = absolute;
    }
  }
  if (document)
    return cai_config_set_default(cfg, section, key, value, error);
  rc = cfg->set(cfg, section, key, value, error);
  if (rc == CAI_OK && is_path)
    rc = cfg->resolve_path(cfg, section, key, &resolved, error);
  else
    resolved = cfg->get(cfg, section, key);
  if (rc == CAI_OK)
    *target = resolved;
  return rc;
}

/** Per-invocation scratch belongs to the heap, including callback reentry. */
typedef struct application_defaults_scratch {
  char path[PATH_MAX];
  char home_path[PATH_MAX];
} application_defaults_scratch;
static int application_defaults_with_scratch(
    cai_config *cfg, cai_cli_options *o, const cai_app_config *app,
    int document, cai_error *error, application_defaults_scratch *scratch) {
  static const char *const root_keys[] = {"config_dir", "state_dir",
                                          "cache_dir", "data_dir"};
  static const char *const variables[] = {"XDG_CONFIG_HOME", "XDG_STATE_HOME",
                                          "XDG_CACHE_HOME", "XDG_DATA_HOME"};
  static const char *const fallbacks[] = {".config", ".local/state", ".cache",
                                          ".local/share"};
  static const char *const home_children[] = {"config", "state", "cache",
                                              "data"};
  const char **roots[4];
  const char *host_roots[4];
  const char **children[7];
  const char *host_children[7];
  const char *parents[7];
  const char **inputs[8];
  static const char *const input_sections[] = {
      "paths",   "store.default", "chrome", "plugins",
      "plugins", "agent",         "review", "agent"};
  static const char *const input_keys[] = {
      "auth_json",
      "client_pem",
      "socket",
      "directory",
      "workspace_directory",
      "developer_instructions_file",
      "developer_instructions_file",
      "initial_developer_instructions_file"};
  static const char *const keys[] = {
      "clipboard_dir", "log_dir",    "pouch_key_file", "export_dir",
      "agents_md",     "skills_dir", "model_metadata"};
  static const char *const suffixes[] = {
      "/clipboard", "",        "/pouch.key",  "/exports",
      "/AGENTS.md", "/skills", "/models.json"};
  const char **namespaces[5];
  static const char *const ns_keys[] = {
      "sessions_namespace", "scopes_namespace", "todo_namespace",
      "messages_namespace", "context_namespace"};
  static const char *const ns_suffixes[] = {"sessions", "scopes", "todo",
                                            "messages", "context"};

  size_t i;
  int rc, n;
  const char *home = o->home_dir != NULL ? o->home_dir
                     : app != NULL       ? app->home_directory
                                         : NULL;
  if (home != NULL) {
    if (home[0] == '\0')
      return fail(error, "home_dir",
                  "application home must be a nonempty path");
    if (absolute_path(scratch->home_path, sizeof(scratch->home_path), home,
                      o->directory, cfg, error) < 0)
      return -1;
    rc = default_string(cfg, o->directory, "paths", "home_dir",
                        scratch->home_path, &o->home_dir, document, 1, error);
    if (rc != CAI_OK)
      return rc;
    home = scratch->home_path;
  }
  roots[0] = &o->config_dir;
  roots[1] = &o->state_dir;
  roots[2] = &o->cache_dir;
  roots[3] = &o->data_dir;
  host_roots[0] = app != NULL ? app->config_directory : NULL;
  host_roots[1] = app != NULL ? app->state_directory : NULL;
  host_roots[2] = app != NULL ? app->cache_directory : NULL;
  host_roots[3] = app != NULL ? app->data_directory : NULL;
  for (i = 0U; i < 4U; i++) {
    const char *v = *roots[i] != NULL ? *roots[i] : host_roots[i];
    if (v == NULL) {
      if (home != NULL) {
        n = snprintf(scratch->path, sizeof(scratch->path), "%s/%s", home,
                     home_children[i]);
        rc = n < 0 || (size_t)n >= sizeof(scratch->path)
                 ? fail(error, NULL, "application home path too long")
                 : CAI_OK;
      } else
        rc = cai_cli_xdg_path_values(scratch->path, sizeof(scratch->path),
                                     cai_config_getenv(cfg, variables[i]),
                                     cai_config_getenv(cfg, "HOME"),
                                     fallbacks[i], o->program_name, error);
      if (rc != CAI_OK)
        return rc;
      v = scratch->path;
    }
    rc = default_string(cfg, o->directory, "paths", root_keys[i], v, roots[i],
                        document, 1, error);
    if (rc != CAI_OK)
      return rc;
  }
  /* For template documentation use the documented root values, not explicit
   * assignments (set_default deliberately does not change runtime settings). */
  if (document) {
    for (i = 0U; i < cfg->field_count(cfg); i++) {
      const cai_config_field *f = cfg->field_at(cfg, i);
      size_t j;
      for (j = 0U; j < 4U; j++)
        if (strcmp(f->section, "paths") == 0 &&
            strcmp(f->key, root_keys[j]) == 0)
          *roots[j] = f->default_value;
    }
  }
  {
    const char *v = o->runtime_dir != NULL ? o->runtime_dir
                    : app != NULL          ? app->runtime_directory
                                           : NULL;
    const char *runtime = cai_config_getenv(cfg, "XDG_RUNTIME_DIR");
    const char *chrome = cfg->get(cfg, "chrome", "socket_directory");
    if (v == NULL) {
      if (home != NULL)
        n = snprintf(scratch->path, sizeof(scratch->path), "%s/run", home);
      else if (runtime != NULL && runtime[0] == '/')
        n = snprintf(scratch->path, sizeof(scratch->path), "%s/%s", runtime,
                     o->program_name);
      else {
        if (!document && runtime != NULL && runtime[0] != '\0' &&
            (chrome == NULL || chrome[0] == '\0'))
          return fail(error, "XDG_RUNTIME_DIR",
                      "Chrome requires an absolute runtime directory");
        n = snprintf(scratch->path, sizeof(scratch->path), "%s", o->cache_dir);
      }
      if (n < 0 || (size_t)n >= sizeof(scratch->path))
        return fail(error, NULL, "application runtime path too long");
      v = scratch->path;
    }
    rc = default_string(cfg, o->directory, "paths", "runtime_dir", v,
                        &o->runtime_dir, document, 1, error);
    if (rc != CAI_OK)
      return rc;
  }
  children[0] = &o->clipboard_dir;
  children[1] = &o->log_dir;
  children[2] = &o->pouch_key_file;
  children[3] = &o->export_dir;
  children[4] = &o->agents_md;
  children[5] = &o->skills_dir;
  children[6] = &o->model_metadata;
  host_children[0] = app != NULL ? app->clipboard_directory : NULL;
  host_children[1] = app != NULL ? app->log_directory : NULL;
  host_children[2] = app != NULL ? app->pouch_key_file : NULL;
  host_children[3] = host_children[4] = host_children[5] = host_children[6] =
      NULL;
  parents[2] = o->state_dir;
  parents[0] = parents[1] = o->cache_dir;
  parents[3] = o->data_dir;
  parents[4] = parents[5] = parents[6] = o->config_dir;
  for (i = 0U; i < 7U; i++) {
    const char *v = *children[i] != NULL ? *children[i] : host_children[i];
    /* Optional discovery retains its "missing is okay" semantics. */
    if (!document && i >= 4U && v == NULL)
      continue;
    if (v == NULL) {
      n = snprintf(scratch->path, sizeof(scratch->path), "%s%s", parents[i],
                   suffixes[i]);
      if (n < 0 || (size_t)n >= sizeof(scratch->path))
        return fail(error, NULL, "application path too long");
      v = scratch->path;
    }
    rc = default_string(cfg, o->directory, i == 2U ? "store.default" : "paths",
                        i == 2U ? "key_file" : keys[i], v, children[i],
                        document, 1, error);
    if (rc != CAI_OK)
      return rc;
  }
  /* Retained inputs stay anchored here before --temp selects its workspace.
   * INI paths are already config-relative absolutes; CLI paths use this
   * selected workspace. Unset optional paths retain automatic discovery. */
  inputs[0] = &o->auth_json;
  inputs[1] = &o->lockd_client_pem;
  inputs[2] = &o->chrome_socket;
  inputs[3] = &o->tools_dir;
  inputs[4] = &o->workspace_tools_dir;
  inputs[5] = &o->developer_instructions_file;
  inputs[6] = &o->reviewer_instructions_file;
  inputs[7] = &o->developer_instructions_override_file;
  for (i = 0U; !document && i < 8U; i++) {
    if (*inputs[i] == NULL)
      continue;
    rc = default_string(cfg, o->directory, input_sections[i], input_keys[i],
                        *inputs[i], inputs[i], 0, 1, error);
    if (rc != CAI_OK)
      return rc;
  }
  if (o->namespace_prefix == NULL)
    o->namespace_prefix = app != NULL && app->namespace_prefix != NULL
                              ? app->namespace_prefix
                              : o->program_name;
  if (o->queue_prefix == NULL)
    o->queue_prefix = app != NULL && app->queue_prefix != NULL
                          ? app->queue_prefix
                          : o->program_name;
  if (!cai_cli_identity_valid(o->queue_prefix))
    return fail(
        error, NULL,
        "queue_prefix must be a single lowercase identifier (up to 32 bytes)");
  rc = default_string(cfg, o->directory, "storage", "namespace_prefix",
                      o->namespace_prefix, &o->namespace_prefix, document, 0,
                      error);
  if (rc == CAI_OK)
    rc = default_string(cfg, o->directory, "messaging", "queue_prefix",
                        o->queue_prefix, &o->queue_prefix, document, 0, error);
  if (rc != CAI_OK)
    return rc;
  namespaces[0] = &o->sessions_namespace;
  namespaces[1] = &o->scopes_namespace;
  namespaces[2] = &o->todo_namespace;
  namespaces[3] = &o->messages_namespace;
  namespaces[4] = &o->context_namespace;
  for (i = 0U; i < 5U; i++) {
    const char *v = *namespaces[i];
    if (v == NULL) {
      n = snprintf(scratch->path, sizeof(scratch->path), "%s.%s",
                   o->namespace_prefix, ns_suffixes[i]);
      if (n < 0 || (size_t)n >= sizeof(scratch->path))
        return fail(error, NULL, "namespace too long");
      v = scratch->path;
    }
    if (v[0] == '\0' || strlen(v) > 128U ||
        strspn(v, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ01234567"
                  "89._-") != strlen(v))
      return fail(error, NULL, "invalid storage namespace");
    rc = default_string(cfg, o->directory, "storage", ns_keys[i], v,
                        namespaces[i], document, 0, error);
    if (rc != CAI_OK)
      return rc;
  }
  if (document) {
    rc = cai_config_set_default(cfg, "agent", "identity", o->program_name,
                                error);
    if (rc == CAI_OK)
      rc = cai_config_set_default(cfg, "client", "api_key_env",
                                  o->default_api_key_env, error);
    if (rc != CAI_OK)
      return rc;
  }
  if (!document) {
    const char *v = cfg->get(cfg, "chrome", "socket_directory");
    if (v == NULL || v[0] == '\0') {
      n = snprintf(scratch->path, sizeof(scratch->path), "%s/chrome",
                   o->runtime_dir);
      if (n < 0 || (size_t)n >= sizeof(scratch->path))
        return fail(error, NULL, "Chrome path too long");
      if (cfg->set(cfg, "chrome", "socket_directory", scratch->path, error) !=
          CAI_OK)
        return -1;
    }
    if (o->identity == NULL)
      o->identity = o->program_name;
  }
  return CAI_OK;
}

static int application_defaults(cai_config *cfg, cai_cli_options *o,
                                const cai_app_config *app, int document,
                                cai_error *error) {
  application_defaults_scratch *scratch =
      (application_defaults_scratch *)calloc(1U, sizeof(*scratch));
  int rc;
  if (scratch == NULL)
    return nomem(error, "allocate application defaults");
  rc = application_defaults_with_scratch(cfg, o, app, document, error, scratch);
  free(scratch);
  return rc;
}

static int app_schema(const cai_config_context *context, cai_config **out,
                      cai_error *error) {
  static const cai_config_field stores[] = {
      {"store.*", "endpoint", CAI_CONFIG_STRING, "",
       "pouch:// root or HTTP(S) lockd endpoint. Each selected store opens "
       "once per app context; equal pouch roots share one process client.",
       NULL, 0U},
      {"store.*", "key_file", CAI_CONFIG_STRING, "",
       "Encryption key for this pouch root. Required for named pouch stores; "
       "a new root generates the key, an existing root requires its key.",
       NULL, CAI_CONFIG_PATH},
      {"store.*", "client_pem", CAI_CONFIG_STRING, "",
       "Optional mTLS client PEM for this HTTP(S) endpoint.", NULL,
       CAI_CONFIG_PATH}};
  cai_config_field extension[sizeof(fields) / sizeof(fields[0])];
  cai_config *sdk = NULL;
  cai_config_field *selected;
  cai_cli_options defaults;
  size_t i, count = 0U;
  int rc;
  cai_cli_options_init(&defaults);
  for (i = 0U; i < sizeof(fields) / sizeof(fields[0]); i++) {
    const cli_field *f = &fields[i];
    const unsigned char *p = (const unsigned char *)&defaults + f->offset;
    extension[i].section = f->section;
    extension[i].key = f->key;
    extension[i].type = f->type;
    extension[i].flags = f->flags;
    extension[i].choices = f->choices;
    extension[i].description = f->description;
    extension[i].default_value =
        f->type == CAI_CONFIG_STRING ? *(const char *const *)p
        : f->type == CAI_CONFIG_BOOL ? (*(const int *)p ? "true" : "false")
                                     : "0";
  }
  rc = cai_config_open(extension, sizeof(extension) / sizeof(extension[0]),
                       context, &sdk, error);
  if (rc != CAI_OK)
    return -1;
  selected = calloc(sdk->field_count(sdk) + sizeof(stores) / sizeof(stores[0]),
                    sizeof(*selected));
  if (selected == NULL) {
    cai_config_close(sdk);
    return fail(error, NULL,
                "cannot allocate application configuration schema");
  }
  for (i = 0U; i < sdk->field_count(sdk); i++) {
    const cai_config_field *f = sdk->field_at(sdk, i);
    if (strcmp(f->section, "response") == 0 ||
        strcmp(f->section, "session_limits") == 0)
      continue;
    if (strcmp(f->section, "runtime") == 0 &&
        strcmp(f->key, "event_queue_limit") != 0 &&
        strcmp(f->key, "steering_queue_limit") != 0 &&
        strcmp(f->key, "turn_queue_limit") != 0 &&
        strcmp(f->key, "logger_disabled") != 0 &&
        strcmp(f->key, "shell_context_max_lines") != 0 &&
        strcmp(f->key, "shell_context_max_bytes") != 0)
      continue;
    selected[count] = *f;
    if (strcmp(f->section, "agent") == 0 && strcmp(f->key, "preset") == 0) {
      selected[count].choices = "smith";
      selected[count].default_value = "smith";
      selected[count].description =
          "Smith agent preset; --review selects isolated review mode.";
    }
    count++;
  }
  for (i = 0U; i < sizeof(stores) / sizeof(stores[0]); i++)
    selected[count++] = stores[i];
  rc = cai_config_open_schema(selected, count, context, out, error);
  free(selected);
  cai_config_close(sdk);
  if (rc != CAI_OK)
    return -1;
  rc = cai_config_set_default(*out, "client", "provider", defaults.provider,
                              error);
  for (i = 0U; rc == CAI_OK && i < sizeof(agent_keys) / sizeof(agent_keys[0]);
       i++)
    rc = cai_config_set_default(
        *out, "agent", agent_keys[i],
        *(const char *const *)((const unsigned char *)&defaults +
                               agent_offsets[i]),
        error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "agent", "image_generation",
                                defaults.image_generation ? "true" : "false",
                                error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "ui", "tool_output", "compact", error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "ui", "theme", defaults.theme, error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "ui", "theme_offset", "0", error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "subagent", "theme_offset", "0", error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "review", "theme_offset", "1", error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "ui", "replay_turns", "10", error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "ui", "prompt_history_limit", "200",
                                error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "messaging", "ack_timeout_ms", "300000",
                                error);
  if (rc == CAI_OK)
    rc = cai_config_set_default(*out, "storage", "conversation_retention_days",
                                "30", error);
  return rc == CAI_OK ? 1 : -1;
}
int cai_cli_app_schema(cai_config **out, cai_error *error) {
  return app_schema(NULL, out, error);
}
static void optional_string(const cai_config *cfg, const char *section,
                            const char *key, const char **out) {
  const char *value = cai_config_get(cfg, section, key);
  if (value != NULL)
    *out = value[0] != '\0' ? value : NULL;
}
/* Read effective [env]/captured values without installing them in the host.
 * Before config construction, NULL reads the bootstrap process environment. */
static const char *app_environment(const cai_config *cfg, const char *prefix,
                                   const char *suffix) {
  char name[384];
  if (snprintf(name, sizeof(name), "%s%s", prefix, suffix) >= (int)sizeof(name))
    return NULL;
  return cfg != NULL ? cai_config_getenv(cfg, name) : getenv(name);
}
static int environment_error(const char *prefix, const char *suffix,
                             cai_error *error) {
  char name[384];
  snprintf(name, sizeof(name), "%s%s", prefix, suffix);
  return fail(error, name,
              error != NULL && error->message != NULL
                  ? error->message
                  : "invalid environment setting");
}
static int tool_environment(cai_config *cfg, const char *prefix,
                            int bootstrap_only, cai_error *error) {
  static const char *const env[] = {"WEB_SEARCH",
                                    "CHROME",
                                    "TODO",
                                    "SEARXNG",
                                    "REVGEO",
                                    "TERMINAL",
                                    "IMAGE_GENERATION",
                                    "REVIEW_SUBAGENT",
                                    "CODEX_AGENTS_MD",
                                    "SEARXNG_URL",
                                    "REVGEO_URL",
                                    "CHROME_SOCKET",
                                    "READ_FILE",
                                    "LIST_FILES",
                                    "APPLY_PATCH",
                                    "VIEW_IMAGE",
                                    "GOALS",
                                    "SKILLS",
                                    "SHELL_CONTEXT",
                                    "SHELL_CONTEXT_MAX_LINES",
                                    "SHELL_CONTEXT_MAX_BYTES",
                                    "REASONING_TOOL",
                                    "NORMAL_REASONING_EFFORT",
                                    "HIGH_REASONING_EFFORT",
                                    "SUBAGENT_STEERING",
                                    "YOLO",
                                    "CAPACITY_RETRY",
                                    "REVIEW_AND_FIX_TOOL"};
  static const char *const sections[] = {
      "agent", "chrome", "agent",   "agent",  "agent",  "agent",   "agent",
      "agent", "agent",  "searxng", "revgeo", "chrome", "agent",   "agent",
      "agent", "agent",  "agent",   "agent",  "ui",     "runtime", "runtime",
      "agent", "agent",  "agent",   "agent",  "agent",  "agent",   "agent"};
  static const char *const keys[] = {"web_search",
                                     "enabled",
                                     "todo",
                                     "searxng",
                                     "revgeo",
                                     "terminal",
                                     "image_generation",
                                     "review_subagent",
                                     "codex_agents_md",
                                     "base_url",
                                     "base_url",
                                     "socket",
                                     "read_file",
                                     "list_files",
                                     "apply_patch",
                                     "view_image",
                                     "goals",
                                     "skills",
                                     "shell_context",
                                     "shell_context_max_lines",
                                     "shell_context_max_bytes",
                                     "reasoning_tool",
                                     "normal_reasoning_effort",
                                     "high_reasoning_effort",
                                     "subagent_steering",
                                     "yolo",
                                     "capacity_retry",
                                     "review_and_fix_tool"};
  size_t i;
  {
    static const char *const aliases[][3] = {
        {"INSECURE", "agent", "insecure"},
        {"EVENT_MULTICAST", "server", "event_multicast"},
        {"EVENT_MULTICAST_BASE", "server", "event_multicast_base"},
        {"EVENT_MULTICAST_COUNT", "server", "event_multicast_count"},
        {"EVENT_MULTICAST_PORT", "server", "event_multicast_port"},
        {"IP_MULTICAST_IF", "server", "ip_multicast_if"},
        {"IP_MULTICAST_TTL", "server", "ip_multicast_ttl"},
        {"DISABLE_MULTICAST_LOOP", "server", "disable_multicast_loop"},
        {"NETWORK_TOOLS", "agent", "network_tools"},
        {"DISABLE_EVENT_STREAM_LISTENER", "agent",
         "disable_event_stream_listener"},
        {"DISABLE_TUI_SHELL", "agent", "disable_tui_shell"},
        {"BROWSER_SHELL", "agent", "browser_shell"},
        {"IMAGE_MAX_BYTES", "agent", "image_max_bytes"},
        {"PLUGINS", "plugins", "enabled"},
        {"TOOLS_DIR", "plugins", "directory"},
        {"WORKSPACE_TOOLS_DIR", "plugins", "workspace_directory"},
        {"MODEL", "agent", "model"},
        {"THEME", "ui", "theme"},
        {"UTC", "ui", "utc"},
        {"PROMPT_LISTENER", "ui", "prompt_listener"},
        {"PROMPT_ADVERTISE", "ui", "prompt_advertise"},
        {"PROTO", "ui", "proto"},
        {"TYPE_SETTINGS", "ui", "type_settings"},
        {"REMOTE_TYPE_SETTINGS", "server", "type_settings"},
        {"PREFER_NATIVE_PAGER", "ui", "prefer_native_pager"},
        {"NO_BANNER", "ui", "no_banner"},
        {"THEME_OFFSET", "ui", "theme_offset"},
        {"SUBAGENT_THEME_OFFSET", "subagent", "theme_offset"},
        {"REVIEW_THEME_OFFSET", "review", "theme_offset"},
        {"STATUS_FIELDS", "ui", "status_fields"},
        {"PROVIDER", "client", "provider"},
        {"REASONING_EFFORT", "agent", "reasoning_effort"},
        {"API_KEY_ENV", "client", "api_key_env"},
        {"ENDPOINT", "client", "base_url"},
        {"HOME", "paths", "home_dir"},
        {"CONFIG_DIR", "paths", "config_dir"},
        {"STATE_DIR", "paths", "state_dir"},
        {"CACHE_DIR", "paths", "cache_dir"},
        {"DATA_DIR", "paths", "data_dir"},
        {"RUNTIME_DIR", "paths", "runtime_dir"},
        {"WORKSPACE_NAME", "server", "workspace_name"},
        {"CLIPBOARD_DIR", "paths", "clipboard_dir"},
        {"LOG_DIR", "paths", "log_dir"},
        {"POUCH_KEY_FILE", "store.default", "key_file"},
        {"DISABLE_COMPRESSION", "storage", "disable_compression"},
        {"EXPORT_DIR", "paths", "export_dir"},
        {"AGENTS_MD", "paths", "agents_md"},
        {"SKILLS_DIR", "paths", "skills_dir"},
        {"MODEL_METADATA", "paths", "model_metadata"},
        {"AUTH_JSON", "paths", "auth_json"},
        {"DEVELOPER_INSTRUCTIONS_FILE", "agent", "developer_instructions_file"},
        {"DISABLE_CHART_INSTRUCTIONS", "agent", "disable_chart_instructions"},
        {"REVIEWER_INSTRUCTIONS_FILE", "review", "developer_instructions_file"},
        {"LOCKD", "store.default", "endpoint"},
        {"SESSIONS_STORE", "storage", "sessions_store"},
        {"AGENTS_STORE", "storage", "agents_store"},
        {"MESSAGING_STORE", "storage", "messaging_store"},
        {"CONTEXT_STORE", "storage", "context_store"},
        {"CONTEXT_NAMESPACE", "storage", "context_namespace"},
        {"CONTEXT", "agent", "context"},
        {"TEMP", "ui", "temporary"},
        {"REPLAY_TURNS", "ui", "replay_turns"},
        {"PROMPT_HISTORY_LIMIT", "ui", "prompt_history_limit"},
        {"CONVERSATION_RETENTION_DAYS", "storage",
         "conversation_retention_days"},
        {"NAMESPACE_PREFIX", "storage", "namespace_prefix"},
        {"QUEUE_PREFIX", "messaging", "queue_prefix"},
        {"TODO_LAYOUT", "ui", "todo_layout"},
        {"FOREGROUND", "terminal", "foreground"},
        {"YIELD_TIME_MS", "terminal", "yield_time_ms"}};
    for (i = 0U; i < sizeof(aliases) / sizeof(aliases[0]); i++) {
      const char *v = app_environment(cfg, prefix, aliases[i][0]);
      char home[PATH_MAX];
      if (bootstrap_only &&
          !cai_cli_agent_bootstrap_field(aliases[i][1], aliases[i][2]))
        continue;
      if (v != NULL && strcmp(aliases[i][0], "HOME") == 0) {
        if (absolute_path(home, sizeof(home), v, NULL, cfg, error) < 0)
          return environment_error(prefix, aliases[i][0], error);
        v = home;
      }
      if (v != NULL &&
          cfg->set(cfg, aliases[i][1], aliases[i][2], v, error) != CAI_OK)
        return environment_error(prefix, aliases[i][0], error);
    }
  }
  for (i = 0U; i < cfg->field_count(cfg); i++) {
    const cai_config_field *f = cfg->field_at(cfg, i);
    char key[256];
    char home[PATH_MAX];
    size_t j;
    const char *v;
    if (bootstrap_only && !cai_cli_agent_bootstrap_field(f->section, f->key))
      continue;
    if (f->section[0] == '\0' || strcmp(f->section, "env") == 0 ||
        strchr(f->section, '*') != NULL || strchr(f->section, '.') != NULL)
      continue;
    if (snprintf(key, sizeof(key), "%s_%s", f->section, f->key) >=
        (int)sizeof(key))
      return fail(error, NULL, "environment setting name too long");
    for (j = 0U; key[j] != '\0'; j++)
      if (key[j] >= 'a' && key[j] <= 'z')
        key[j] = (char)(key[j] - 'a' + 'A');
    v = app_environment(cfg, prefix, key);
    if (v != NULL && strcmp(key, "PATHS_HOME_DIR") == 0) {
      if (absolute_path(home, sizeof(home), v, NULL, cfg, error) < 0)
        return environment_error(prefix, key, error);
      v = home;
    }
    if (v != NULL && cfg->set(cfg, f->section, f->key, v, error) != CAI_OK)
      return -1;
  }
  if (bootstrap_only)
    return 1;
  if (app_environment(cfg, prefix, "BOARD") != NULL &&
      cai_config_set(cfg, "todo", "default_board",
                     app_environment(cfg, prefix, "BOARD"), error) != CAI_OK)
    return environment_error(prefix, "BOARD", error);
  if (app_environment(cfg, prefix, "MESSAGING") != NULL &&
      cai_config_set(cfg, "messaging", "enabled",
                     app_environment(cfg, prefix, "MESSAGING"),
                     error) != CAI_OK)
    return environment_error(prefix, "MESSAGING", error);
  if (app_environment(cfg, prefix, "MESSAGE_QUEUE") != NULL &&
      cai_config_set(cfg, "messaging", "queue_name",
                     app_environment(cfg, prefix, "MESSAGE_QUEUE"),
                     error) != CAI_OK)
    return environment_error(prefix, "MESSAGE_QUEUE", error);
  if (app_environment(cfg, prefix, "ENABLE_AUTO_ENQUEUE") != NULL &&
      cai_config_set(cfg, "messaging", "enable_auto_enqueue",
                     app_environment(cfg, prefix, "ENABLE_AUTO_ENQUEUE"),
                     error) != CAI_OK)
    return environment_error(prefix, "ENABLE_AUTO_ENQUEUE", error);
  if (app_environment(cfg, prefix, "MESSAGE_ACK_TIMEOUT_MS") != NULL &&
      cai_config_set(cfg, "messaging", "ack_timeout_ms",
                     app_environment(cfg, prefix, "MESSAGE_ACK_TIMEOUT_MS"),
                     error) != CAI_OK)
    return environment_error(prefix, "MESSAGE_ACK_TIMEOUT_MS", error);
  if (app_environment(cfg, prefix, "MESSAGE_DELAY_SECONDS") != NULL &&
      cai_config_set(cfg, "messaging", "delay_seconds",
                     app_environment(cfg, prefix, "MESSAGE_DELAY_SECONDS"),
                     error) != CAI_OK)
    return environment_error(prefix, "MESSAGE_DELAY_SECONDS", error);
  if (app_environment(cfg, prefix, "MCP") != NULL &&
      cai_config_set(cfg, "agent", "mcp", app_environment(cfg, prefix, "MCP"),
                     error) != CAI_OK)
    return environment_error(prefix, "MCP", error);
  if (app_environment(cfg, prefix, "SERVICE_TIER") != NULL &&
      cai_config_set(cfg, "agent", "service_tier",
                     app_environment(cfg, prefix, "SERVICE_TIER"),
                     error) != CAI_OK)
    return environment_error(prefix, "SERVICE_TIER", error);
  for (i = 0U; i < sizeof(env) / sizeof(env[0]); i++) {
    const char *value = app_environment(cfg, prefix, env[i]);
    if (value != NULL &&
        cai_config_set(cfg, sections[i], keys[i], value, error) != CAI_OK)
      return environment_error(prefix, env[i], error);
  }
  return 1;
}
static const char *startup_environment(const cai_config_context *startup,
                                       const char *prefix, const char *suffix) {
  char name[384];
  if (snprintf(name, sizeof(name), "%s%s", prefix, suffix) >= (int)sizeof(name))
    return NULL;
  return startup != NULL && startup->environment != NULL
             ? cai_environment_get(startup->environment, name)
             : getenv(name);
}
static int startup_path(char *out, size_t capacity, const char *path,
                        const char *directory,
                        const cai_config_context *startup, cai_error *error) {
  int n;
  if (path[0] != '~' || path[1] != '/')
    return absolute_path(out, capacity, path, directory, NULL, error);
  {
    const char *home = startup_environment(startup, "", "HOME");
    if (home == NULL || home[0] != '/')
      return fail(error, path, "set an absolute HOME to expand this path");
    n = snprintf(out, capacity, "%s/%s", home, path + 2U);
  }
  return n < 0 || (size_t)n >= capacity
             ? fail(error, path, "application path is too long")
             : 1;
}

/** Per-invocation scratch belongs to the heap, including callback reentry. */
typedef struct cai_cli_configure_at_scratch {
  cai_cli_options early, defaults, documented;
  char selected[PATH_MAX];
  char config_root[PATH_MAX];
  char home_root[PATH_MAX];
  char workspace[PATH_MAX];
  char startup_directory[PATH_MAX];
} cai_cli_configure_at_scratch;

void cai_cli_session_provider_options(cai_config *cfg, const char *provider,
                                      cai_cli_options *options) {
  const char *configured = cai_config_get(cfg, "client", "provider");
  int custom = strcmp(provider, "custom") == 0;
  const char *model = NULL;
  if (configured == NULL || *configured == '\0')
    configured = "siwc";
  if (custom || strcmp(configured, provider) == 0)
    optional_string(cfg, "agent", "model", &model);
  options->session_provider = options->provider = provider;
  options->endpoint = options->api_key_env = NULL;
  if (custom) {
    optional_string(cfg, "client", "base_url", &options->endpoint);
    optional_string(cfg, "client", "api_key_env", &options->api_key_env);
  }
  options->model = model != NULL ? model : CAI_MODEL_GPT_6_LUNA;
  options->model_configured = model != NULL;
  options->model_explicit = 0;
}

static int cai_cli_configure_at_with_scratch(
    int argc, char *const *argv, cai_cli_options *options,
    cai_config **configuration, const cai_app_config *application,
    const cai_config_context *startup, cai_error *error,
    cai_cli_configure_at_scratch *scratch, cai_config *loaded,
    int repository_stage, cai_config **seed) {

  cai_config *cfg = NULL;
  const char *value, *resolved;

  cai_config_context context;
  struct stat workspace_status;
  size_t i;
  int rc, n, config_dir_flag, home_flag;
  *configuration = NULL;
  cai_cli_options_init(&scratch->defaults);
  scratch->defaults.program_name =
      application != NULL && application->program_name != NULL
          ? application->program_name
          : CAI_APP_DEFAULT_PROGRAM_NAME;
  scratch->defaults.invocation_name =
      application != NULL && application->invocation_name != NULL
          ? application->invocation_name
          : scratch->defaults.program_name;
  if (cai_cli_environment_prefix(
          application, scratch->defaults.environment_prefix, error) != CAI_OK)
    return -1;
  snprintf(scratch->defaults.default_api_key_env,
           sizeof(scratch->defaults.default_api_key_env), "%sAPI_KEY",
           scratch->defaults.environment_prefix);
  scratch->defaults.config_file = startup_environment(
      startup, scratch->defaults.environment_prefix, "CONFIG");
  scratch->defaults.home_dir = startup_environment(
      startup, scratch->defaults.environment_prefix, "PATHS_HOME_DIR");
  if (scratch->defaults.home_dir == NULL)
    scratch->defaults.home_dir = startup_environment(
        startup, scratch->defaults.environment_prefix, "HOME");
  scratch->defaults.config_dir = startup_environment(
      startup, scratch->defaults.environment_prefix, "CONFIG_DIR");
  rc = cai_cli_read_options(argc, argv, &scratch->defaults, &scratch->early);
  config_dir_flag = scratch->early.config_dir != scratch->defaults.config_dir;
  home_flag = scratch->early.home_dir != scratch->defaults.home_dir;
  if (rc < 0 ||
      (rc == 0 && (!scratch->early.dump_config || scratch->early.help ||
                   scratch->early.version || scratch->early.list_themes))) {
    *options = scratch->early;
    if (scratch->early.help)
      return cai_cli_help_print(scratch->defaults.program_name,
                                scratch->defaults.invocation_name,
                                scratch->defaults.environment_prefix) == CAI_OK
                 ? 0
                 : -1;
    if (scratch->early.version)
      puts(CAI_VERSION_STRING);
    return rc;
  }
  if (application != NULL) {
    if (scratch->early.config_file == NULL && !scratch->early.no_config) {
      scratch->early.config_file = application->config_file;
      scratch->early.no_config = application->no_config;
    }
    if (scratch->early.config_dir == NULL)
      scratch->early.config_dir = application->config_directory;
    if (scratch->early.home_dir == NULL)
      scratch->early.home_dir = application->home_directory;
  }
  {
    const char *directory = startup != NULL ? startup->directory : NULL;
    const char *path =
        scratch->early.directory != NULL ? scratch->early.directory : ".";
    if (directory == NULL) {
      if (getcwd(scratch->startup_directory,
                 sizeof(scratch->startup_directory)) == NULL)
        return fail(error, NULL, "cannot capture startup directory");
      directory = scratch->startup_directory;
    }
    if (startup_path(scratch->selected, sizeof(scratch->selected), path,
                     directory, startup, error) < 0)
      return -1;
  }
  if (realpath(scratch->selected, scratch->workspace) == NULL ||
      stat(scratch->workspace, &workspace_status) != 0 ||
      !S_ISDIR(workspace_status.st_mode))
    return fail(error, scratch->early.directory,
                "cannot resolve workspace directory");
  memset(&context, 0, sizeof(context));
  context.directory = scratch->workspace;
  context.environment = startup != NULL ? startup->environment : NULL;
  scratch->config_root[0] = '\0';
  if (scratch->early.home_dir != NULL) {
    if (scratch->early.home_dir[0] == '\0')
      return fail(error, "home_dir",
                  "application home must be a nonempty path");
    if (startup_path(scratch->home_root, sizeof(scratch->home_root),
                     scratch->early.home_dir, scratch->workspace, startup,
                     error) < 0)
      return -1;
    scratch->early.home_dir = scratch->home_root;
  }
  if (scratch->early.config_dir != NULL &&
      startup_path(scratch->config_root, sizeof(scratch->config_root),
                   scratch->early.config_dir, scratch->workspace, startup,
                   error) < 0)
    return -1;
  if (scratch->early.config_dir == NULL) {
    if (scratch->early.home_dir != NULL) {
      n = snprintf(scratch->config_root, sizeof(scratch->config_root),
                   "%s/config", scratch->early.home_dir);
      if (n < 0 || (size_t)n >= sizeof(scratch->config_root))
        return fail(error, NULL, "application home path too long");
    } else if (cai_cli_xdg_path_values(
                   scratch->config_root, sizeof(scratch->config_root),
                   startup_environment(startup, "", "XDG_CONFIG_HOME"),
                   startup_environment(startup, "", "HOME"), ".config",
                   scratch->defaults.program_name, error) != CAI_OK)
      return -1;
  }
  if (loaded != NULL) {
    cfg = loaded;
    rc = 1;
  } else
    rc = app_schema(&context, &cfg, error);
  if (rc < 0) {
    cai_config_close(cfg);
    return -1;
  }
  *configuration = cfg;
  if (scratch->early.dump_config) {
    cai_sink *sink = NULL;
    FILE *file = stdout;
    scratch->documented = scratch->early;
    scratch->documented.directory = scratch->workspace;
    scratch->documented.config_dir = scratch->config_root;
    *options = scratch->early;
    if (application_defaults(cfg, &scratch->documented, application, 1,
                             error) != CAI_OK)
      return -1;
    if (scratch->early.dump_config_file != NULL) {
      if (absolute_path(scratch->selected, sizeof(scratch->selected),
                        scratch->early.dump_config_file, scratch->workspace,
                        cfg, error) < 0)
        return -1;
      file = fopen(scratch->selected, "wb");
      if (file == NULL)
        return fail(error, scratch->early.dump_config_file,
                    "cannot open configuration template output");
    }
    rc = cai_sink_file(file, 0, &sink, error);
    if (rc == CAI_OK)
      rc = cfg->write_template(cfg, sink, error);
    cai_sink_close(sink);
    if (fflush(file) != 0 && rc == CAI_OK)
      rc = fail(error, scratch->early.dump_config_file,
                "cannot flush configuration template output");
    if (file != stdout && fclose(file) != 0 && rc == CAI_OK)
      rc = fail(error, scratch->early.dump_config_file,
                "cannot close configuration template output");
    return rc == CAI_OK ? 0 : -1;
  }
  if (loaded == NULL && !scratch->early.no_config) {
    if (scratch->early.config_file != NULL)
      rc = absolute_path(scratch->selected, sizeof(scratch->selected),
                         scratch->early.config_file, scratch->workspace, cfg,
                         error);
    else {
      n = snprintf(scratch->selected, sizeof(scratch->selected),
                   "%s/config.ini", scratch->config_root);
      rc = n < 0 || (size_t)n >= sizeof(scratch->selected)
               ? fail(error, NULL, "configuration path too long")
               : 1;
    }
    if (rc < 0)
      return -1;
    scratch->documented = scratch->early;
    scratch->documented.directory = scratch->workspace;
    scratch->documented.config_dir = scratch->config_root;
    if (application_defaults(cfg, &scratch->documented, application, 1,
                             error) != CAI_OK)
      return -1;
    if (!repository_stage &&
        cfg->create_template_file(cfg, scratch->selected, error) != CAI_OK)
      return -1;
    if (repository_stage && lstat(scratch->selected, &workspace_status) != 0 &&
        errno == ENOENT && scratch->early.config_file == NULL) {
      /* Built-in bootstrap paths work without creating a disk agent config. */
    } else if (cai_config_load_file(cfg, scratch->selected, error) != CAI_OK)
      return -1;
  }
  /* Capture only declared initialization settings. CLI/embedding overrides
   * and automatic paths belong to this invocation, not the stored agent. */
  if (seed != NULL && cai_config_clone(cfg, seed, error) != CAI_OK)
    return -1;
  /* Host environment entries participate in the normal explicit env policy. */
  if (scratch->early.headless) {
    scratch->defaults.server_persist = 1;
    if (cfg->set_default(cfg, "server", "persist", "true", error) != CAI_OK)
      return -1;
  }
  for (i = 0U; application != NULL && i < application->setting_count; i++) {
    const cai_app_setting *s = &application->settings[i];
    if ((strcmp(s->section, "env") == 0 || s->section[0] == '\0') &&
        cfg->set(cfg, s->section, s->key, s->value, error) != CAI_OK)
      return -1;
  }
  if (loaded == NULL &&
      tool_environment(cfg, scratch->defaults.environment_prefix,
                       repository_stage, error) < 0)
    return -1;
  if (app_environment(cfg, scratch->defaults.environment_prefix,
                      "CONFIG_DIR") != NULL &&
      cfg->set(cfg, "paths", "config_dir", scratch->config_root, error) !=
          CAI_OK)
    return -1;
  for (i = 0U; application != NULL && i < application->setting_count; i++) {
    const cai_app_setting *s = &application->settings[i];
    if (strcmp(s->section, "env") != 0 && s->section[0] != '\0' &&
        cfg->set(cfg, s->section, s->key, s->value, error) != CAI_OK)
      return -1;
  }
  scratch->defaults.config_file = scratch->early.config_file;
  if (!repository_stage && cfg->get(cfg, "ui", "todo_layout") != NULL)
    scratch->defaults.control_explicit |= CAI_CLI_CONTROL_TODO_LAYOUT;
  for (i = 0U; application != NULL && i < application->setting_count; ++i)
    if (strcmp(application->settings[i].section, "ui") == 0 &&
        strcmp(application->settings[i].key, "todo_layout") == 0)
      scratch->defaults.control_explicit |= CAI_CLI_CONTROL_TODO_LAYOUT;
  if (scratch->early.config_file != NULL)
    scratch->defaults.owner_explicit[CAI_CLI_OWNER_config_file] = 1U;
  /* Capture explicit INI/environment/host settings before derived automatic
   * paths are stored. Defaults alone never constrain an existing owner. */
#define CAI_CLI_OWNER_CONFIG(section, key, member, type)                       \
  if (cfg->get(cfg, section, key) != NULL &&                                   \
      (!repository_stage || cai_cli_agent_bootstrap_field(section, key)))      \
    scratch->defaults.owner_explicit[CAI_CLI_OWNER_##member] = 1U;
  CAI_CLI_OWNER_FIELDS(CAI_CLI_OWNER_CONFIG)
#undef CAI_CLI_OWNER_CONFIG
  for (i = 0U; application != NULL && i < application->setting_count; ++i) {
    const cai_app_setting *setting = &application->settings[i];
#define CAI_CLI_OWNER_SETTING(s, k, member, type)                              \
  if (strcmp(setting->section, s) == 0 && strcmp(setting->key, k) == 0)        \
    scratch->defaults.owner_explicit[CAI_CLI_OWNER_##member] = 1U;
    CAI_CLI_OWNER_FIELDS(CAI_CLI_OWNER_SETTING)
#undef CAI_CLI_OWNER_SETTING
  }
  if (cfg->get(cfg, "runtime", "shell_context_max_lines") != NULL)
    scratch->defaults.owner_explicit[CAI_CLI_OWNER_shell_context_max_lines] =
        1U;
  if (cfg->get(cfg, "runtime", "shell_context_max_bytes") != NULL)
    scratch->defaults.owner_explicit[CAI_CLI_OWNER_shell_context_max_bytes] =
        1U;
  for (i = 0U; i < cfg->section_count(cfg); ++i)
    if (strncmp(cfg->section_at(cfg, i), "store.", 6U) == 0)
      scratch->defaults.owner_explicit[CAI_CLI_OWNER_sessions_store] =
          scratch->defaults.owner_explicit[CAI_CLI_OWNER_messaging_store] = 1U;
  {
    long long replay = cai_config_get_integer(cfg, "ui", "replay_turns", 10LL);
    if (replay < -1LL || replay > LONG_MAX)
      return fail(error, NULL,
                  "ui.replay_turns requires -1, 0 or a positive count");
    scratch->defaults.replay_turns = (long)replay;
  }
  {
    long long limit =
        cai_config_get_integer(cfg, "ui", "prompt_history_limit", 200LL);
    if (limit < 0LL || limit > INT_MAX)
      return fail(
          error, NULL,
          "ui.prompt_history_limit requires a nonnegative count up to INT_MAX");
    scratch->defaults.prompt_history_limit = (int)limit;
  }
  scratch->defaults.no_config = scratch->early.no_config;
  {
    long long days = cai_config_get_integer(
        cfg, "storage", "conversation_retention_days", 30LL);
    if (days < 0LL || days > LONG_MAX / 86400L)
      return fail(error, NULL,
                  "storage.conversation_retention_days exceeds the supported "
                  "day range");
    scratch->defaults.conversation_retention_days = (long)days;
  }
  scratch->defaults.shell_context_max_lines = (size_t)cai_config_get_integer(
      cfg, "runtime", "shell_context_max_lines", 5000LL);
  scratch->defaults.shell_context_max_bytes = (size_t)cai_config_get_integer(
      cfg, "runtime", "shell_context_max_bytes", 4194304LL);
  if (scratch->defaults.shell_context_max_lines == 0U)
    scratch->defaults.shell_context_max_lines = 5000U;
  if (scratch->defaults.shell_context_max_bytes == 0U)
    scratch->defaults.shell_context_max_bytes = 4194304U;
  if (scratch->defaults.shell_context_max_bytes < 4U)
    return fail(error, NULL, "shell_context_max_bytes must be at least 4");
  optional_string(cfg, "client", "provider", &scratch->defaults.provider);
  {
    int selected;
    const char *backend, *session_id;
    const char *provider = cai_cli_agent_configuration_provider(
        cfg, &selected, &backend, &session_id);
    if (provider != NULL && (selected || !scratch->early.provider_explicit ||
                             strcmp(provider, scratch->early.provider) == 0))
      scratch->defaults.session_provider = provider;
    if (backend != NULL && !selected && scratch->early.provider_explicit &&
        !cai_cli_options_utility(&scratch->early)) {
      if (*backend == '\0')
        backend = provider != NULL ? provider : scratch->defaults.provider;
      if (strcmp(backend, scratch->early.provider) != 0) {
        scratch->defaults.session_provider = scratch->early.provider;
        scratch->defaults.activation_source = backend;
        scratch->defaults.activation_session = session_id;
        scratch->defaults.activate_provider = 1;
      }
    }
  }
  scratch->defaults.event_multicast_count = (long)cai_config_get_integer(
      cfg, "server", "event_multicast_count", 254LL);
  scratch->defaults.event_multicast_port = (long)cai_config_get_integer(
      cfg, "server", "event_multicast_port", 49189LL);
  scratch->defaults.ip_multicast_ttl =
      (long)cai_config_get_integer(cfg, "server", "ip_multicast_ttl", 1LL);
  scratch->defaults.image_max_bytes =
      cai_config_get_integer(cfg, "agent", "image_max_bytes", 0LL);
  if (scratch->defaults.image_max_bytes < 0 ||
      scratch->defaults.image_max_bytes > INT_MAX)
    return fail(error, NULL, "agent.image_max_bytes must be 0..2147483647");
  scratch->defaults.theme_offset =
      cai_config_get_integer(cfg, "ui", "theme_offset", 0LL);
  scratch->defaults.subagent_theme_offset =
      cai_config_get_integer(cfg, "subagent", "theme_offset", 0LL);
  scratch->defaults.review_theme_offset =
      cai_config_get_integer(cfg, "review", "theme_offset", 1LL);
  for (i = 0U; i < sizeof(agent_keys) / sizeof(agent_keys[0]); i++)
    if (i >= 3U ||
        ((value = cai_config_get(cfg, "agent", agent_keys[i])) != NULL &&
         value[0] != '\0'))
      optional_string(cfg, "agent", agent_keys[i],
                      (const char **)((unsigned char *)&scratch->defaults +
                                      agent_offsets[i]));
  for (i = 0U; i < sizeof(review_keys) / sizeof(review_keys[0]); i++)
    optional_string(cfg, "review", review_keys[i],
                    (const char **)((unsigned char *)&scratch->defaults +
                                    review_offsets[i]));
  value = cai_config_get(cfg, "agent", "model");
  scratch->defaults.model_configured = value != NULL && value[0] != '\0';
  scratch->defaults.image_generation = cai_config_get_bool(
      cfg, "agent", "image_generation", scratch->defaults.image_generation);
  scratch->defaults.terminal =
      cai_config_get_bool(cfg, "agent", "terminal", scratch->defaults.terminal);
  scratch->defaults.terminal_allow_network =
      cai_config_get_bool(cfg, "terminal", "allow_network", 0);
  scratch->defaults.foreground =
      cai_config_get_bool(cfg, "terminal", "foreground", 0);
  {
    long long interval =
        cai_config_get_integer(cfg, "terminal", "default_yield_time_ms",
                               CAI_TERMINAL_DEFAULT_YIELD_TIME_MS);
    if (interval == 0LL)
      interval = CAI_TERMINAL_DEFAULT_YIELD_TIME_MS;
    interval =
        cai_config_get_integer(cfg, "terminal", "yield_time_ms", interval);
    if (interval < 0LL || interval > 30000LL)
      return fail(error, NULL, "yield_time_ms must be 0..30000");
    scratch->defaults.yield_time_ms = (long)interval;
  }
  if (scratch->defaults.yield_time_ms == 0L) {
    scratch->defaults.foreground = 1;
    scratch->defaults.yield_time_ms = CAI_TERMINAL_DEFAULT_YIELD_TIME_MS;
  }
  scratch->defaults.yolo =
      cai_config_get_bool(cfg, "agent", "yolo", scratch->defaults.yolo);
  scratch->defaults.insecure =
      cai_config_get_bool(cfg, "agent", "insecure", scratch->defaults.insecure);
  scratch->defaults.review_subagent = cai_config_get_bool(
      cfg, "agent", "review_subagent", scratch->defaults.review_subagent);
  scratch->defaults.review_and_fix_tool =
      cai_config_get_bool(cfg, "agent", "review_and_fix_tool",
                          scratch->defaults.review_and_fix_tool);
  scratch->defaults.subagent_steering = cai_config_get_bool(
      cfg, "agent", "subagent_steering", scratch->defaults.subagent_steering);
  scratch->defaults.capacity_retry = cai_config_get_bool(
      cfg, "agent", "capacity_retry", scratch->defaults.capacity_retry);
  scratch->defaults.codex_agents_md = cai_config_get_bool(
      cfg, "agent", "codex_agents_md", scratch->defaults.codex_agents_md);
  scratch->defaults.web_search = cai_config_get_bool(
      cfg, "agent", "web_search", scratch->defaults.web_search);
  scratch->defaults.chrome =
      cai_config_get_bool(cfg, "chrome", "enabled", scratch->defaults.chrome);
  scratch->defaults.todo =
      cai_config_get_bool(cfg, "agent", "todo", scratch->defaults.todo);
  scratch->defaults.disable_compression =
      cai_config_get_bool(cfg, "storage", "disable_compression",
                          scratch->defaults.disable_compression);
  optional_string(cfg, "todo", "default_board", &scratch->defaults.board);
  scratch->defaults.messaging = cai_config_get_bool(
      cfg, "messaging", "enabled", scratch->defaults.messaging);
  scratch->defaults.context =
      cai_config_get_bool(cfg, "agent", "context", scratch->defaults.context);
  scratch->defaults.enable_auto_enqueue =
      cai_config_get_bool(cfg, "messaging", "enable_auto_enqueue", 0);
  {
    long long timeout =
        cai_config_get_integer(cfg, "messaging", "ack_timeout_ms", 300000LL);
    if (timeout <= 0 || timeout > 86400000LL)
      return fail(error, NULL,
                  "messaging.ack_timeout_ms must be between 1 and 86400000");
    scratch->defaults.message_ack_timeout_ms = (long)timeout;
  }
  {
    long long delay =
        cai_config_get_integer(cfg, "messaging", "delay_seconds", 0LL);
    if (delay < 0 || delay > LONG_MAX)
      return fail(
          error, NULL,
          "messaging.delay_seconds must be nonnegative and fit in long");
    scratch->defaults.message_delay_seconds = (long)delay;
  }
  scratch->defaults.searxng =
      cai_config_get_bool(cfg, "agent", "searxng", scratch->defaults.searxng);
  scratch->defaults.revgeo =
      cai_config_get_bool(cfg, "agent", "revgeo", scratch->defaults.revgeo);
  scratch->defaults.read_file = cai_config_get_bool(
      cfg, "agent", "read_file", scratch->defaults.read_file);
  scratch->defaults.list_files = cai_config_get_bool(
      cfg, "agent", "list_files", scratch->defaults.list_files);
  scratch->defaults.apply_patch = cai_config_get_bool(
      cfg, "agent", "apply_patch", scratch->defaults.apply_patch);
  scratch->defaults.view_image = cai_config_get_bool(
      cfg, "agent", "view_image", scratch->defaults.view_image);
  scratch->defaults.goals =
      cai_config_get_bool(cfg, "agent", "goals", scratch->defaults.goals);
  scratch->defaults.reasoning_tool = cai_config_get_bool(
      cfg, "agent", "reasoning_tool", scratch->defaults.reasoning_tool);
  optional_string(cfg, "agent", "normal_reasoning_effort",
                  &scratch->defaults.normal_reasoning_effort);
  optional_string(cfg, "agent", "high_reasoning_effort",
                  &scratch->defaults.high_reasoning_effort);
  scratch->defaults.skills =
      cai_config_get_bool(cfg, "agent", "skills", scratch->defaults.skills);
  optional_string(cfg, "searxng", "base_url", &scratch->defaults.searxng_url);
  optional_string(cfg, "revgeo", "base_url", &scratch->defaults.revgeo_url);
  if (cai_config_resolve_path(cfg, "chrome", "socket", &resolved, error) !=
      CAI_OK)
    return -1;
  scratch->defaults.chrome_socket = resolved;
  for (i = 0U; i < sizeof(fields) / sizeof(fields[0]); i++) {
    const cli_field *f = &fields[i];
    unsigned char *p = (unsigned char *)&scratch->defaults + f->offset;
    if (f->type == CAI_CONFIG_STRING) {
      if ((f->flags & CAI_CONFIG_PATH) != 0U) {
        if (cai_config_resolve_path(cfg, f->section, f->key, &resolved,
                                    error) != CAI_OK)
          return -1;
        if (cai_config_get(cfg, f->section, f->key) != NULL)
          *(const char **)p = resolved;
      } else
        optional_string(cfg, f->section, f->key, (const char **)p);
    } else if (f->type == CAI_CONFIG_BOOL)
      *(int *)p = cai_config_get_bool(cfg, f->section, f->key, *(int *)p);
  }
  {
    cai_cli_typing selected;
    if (!cai_cli_typing_parse(scratch->defaults.type_settings, &selected))
      return fail(error, NULL,
                  "ui.type_settings requires " CAI_CLI_TYPING_FORMAT);
    if (!cai_cli_typing_parse(scratch->defaults.remote_type_settings,
                              &selected))
      return fail(error, NULL,
                  "server.type_settings requires " CAI_CLI_TYPING_FORMAT);
  }
  if (strcmp(scratch->defaults.proto, "tcpv4") &&
      strcmp(scratch->defaults.proto, "tcpv6"))
    return fail(error, NULL, "ui.proto must be tcpv4 or tcpv6");
  if (strcmp(scratch->early.provider_explicit ? scratch->early.provider
                                              : scratch->defaults.provider,
             "custom") == 0) {
    optional_string(cfg, "client", "base_url", &scratch->defaults.endpoint);
    optional_string(cfg, "client", "api_key_env",
                    &scratch->defaults.api_key_env);
  }
  /* Resolve the complete selected schema, including supplemental SDK paths,
   * before either runtime application or attachment identity projection. Named
   * store paths have their own shared resolver below. */
  for (i = 0U; i < cai_config_field_count(cfg); ++i) {
    const cai_config_field *f = cai_config_field_at(cfg, i);
    if ((f->flags & CAI_CONFIG_PATH) != 0U && strchr(f->section, '*') == NULL &&
        cai_config_resolve_path(cfg, f->section, f->key, &resolved, error) !=
            CAI_OK)
      return -1;
  }
  /* Login operations select credentials without entering a temporary workspace.
   */
  if (cai_cli_options_login_utility(&scratch->early))
    scratch->defaults.temporary = 0;
  rc = cai_cli_read_options(argc, argv, &scratch->defaults, options);
  if (rc <= 0)
    return rc;
  if (options->session_provider != NULL) {
    const char *model = options->model;
    int model_explicit = options->model_explicit;
    int same_provider =
        strcmp(options->provider, options->session_provider) == 0;
    cai_cli_session_provider_options(cfg, options->session_provider, options);
    if (model_explicit) {
      options->model = model;
      options->model_explicit = 1;
    }
    if (same_provider) {
      if (scratch->early.endpoint != NULL)
        options->endpoint = scratch->early.endpoint;
      if (scratch->early.api_key_env != NULL)
        options->api_key_env = scratch->early.api_key_env;
    }
  }
  if (home_flag ||
      (options->home_dir == NULL && scratch->early.home_dir != NULL)) {
    if (default_string(cfg, options->directory, "paths", "home_dir",
                       scratch->early.home_dir, &options->home_dir, 0, 1,
                       error) != CAI_OK)
      return -1;
  }
  if (config_dir_flag ||
      (options->config_dir == NULL && scratch->early.config_dir != NULL)) {
    if (cfg->set(cfg, "paths", "config_dir", scratch->config_root, error) !=
        CAI_OK)
      return -1;
    options->config_dir = cfg->get(cfg, "paths", "config_dir");
  }
  /* Explicit CLI selection was already canonicalized before configuration;
   * do not resolve that relative argv spelling against the host cwd again. */
  if (scratch->early.directory == NULL && options->directory != NULL) {
    if (realpath(options->directory, scratch->workspace) == NULL ||
        stat(scratch->workspace, &workspace_status) != 0 ||
        !S_ISDIR(workspace_status.st_mode))
      return fail(error, options->directory,
                  "cannot resolve configured workspace directory");
  }
  if (cfg->set(cfg, "paths", "directory", scratch->workspace, error) != CAI_OK)
    return -1;
  options->directory = cfg->get(cfg, "paths", "directory");
  if (application_defaults(cfg, options, application, 0, error) != CAI_OK)
    return -1;
  /* Every receiver sees the same source-relative store paths, including
   * frontend admission fingerprints. This stays in memory and precedes any
   * temporary workspace transition or SDK client construction. */
  if (cai_cli_stores_resolve(cfg, error) != CAI_OK)
    return -1;
  /* When loading a stored agent, its endpoint and model are read next. */
  rc = seed != NULL ? cai_cli_validate_bootstrap_options(options)
                    : cai_cli_validate_options(options);
  if (rc < 0)
    return -1;
  {
    cai_cli_status_fields selection;
    const char *reason =
        cai_cli_status_fields_parse(options->status_fields, &selection);
    if (reason != NULL)
      return fail(error, "ui.status_fields", reason);
  }
  return 1;
}

int cai_cli_configure_at(int argc, char *const *argv, cai_cli_options *options,
                         cai_config **configuration,
                         const cai_app_config *application,
                         const cai_config_context *startup, cai_error *error) {
  cai_cli_configure_at_scratch *scratch =
      (cai_cli_configure_at_scratch *)calloc(1U, sizeof(*scratch));
  int rc;
  *configuration = NULL;
  if (scratch == NULL)
    return nomem(error, "allocate application configuration");
  rc = cai_cli_configure_at_with_scratch(argc, argv, options, configuration,
                                         application, startup, error, scratch,
                                         NULL, 0, NULL);
  free(scratch);
  return rc;
}

int cai_cli_configure_stored_at(int argc, char *const *argv, cai_config *stored,
                                cai_cli_options *options,
                                cai_config **configuration,
                                const cai_app_config *application,
                                const cai_config_context *startup,
                                cai_error *error) {
  cai_cli_configure_at_scratch *scratch = calloc(1U, sizeof(*scratch));
  int rc;
  *configuration = stored;
  if (scratch == NULL)
    return nomem(error, "allocate selected agent configuration");
  rc = cai_cli_configure_at_with_scratch(argc, argv, options, configuration,
                                         application, startup, error, scratch,
                                         stored, 1, NULL);
  if (*configuration == NULL)
    *configuration = stored;
  free(scratch);
  return rc;
}

int cai_cli_configure_agent_at(int argc, char *const *argv,
                               cai_cli_options *options,
                               cai_config **configuration,
                               const cai_app_config *application,
                               const cai_config_context *startup,
                               cai_error *error) {
  cai_cli_configure_at_scratch *scratch = calloc(1U, sizeof(*scratch));
  cai_config *bootstrap = NULL, *stored = NULL, *seed = NULL;
  int rc;
  *configuration = NULL;
  if (scratch == NULL)
    return nomem(error, "allocate stored agent configuration");
  rc = cai_cli_configure_at_with_scratch(argc, argv, options, &bootstrap,
                                         application, startup, error, scratch,
                                         NULL, 1, &seed);
  if (rc <= 0 ||
      (cai_cli_options_utility(options) &&
       options->dump_developer_instructions == NULL &&
       (options->agent_build == NULL || options->agent_use == NULL) &&
       !cai_cli_options_login_utility(options))) {
    *configuration = bootstrap;
    cai_config_close(seed);
    free(scratch);
    return rc;
  }
  if (options->server == NULL && !cai_cli_options_login_utility(options) &&
      cai_cli_store_options(bootstrap, options, options->sessions_store,
                            &scratch->early, error) != CAI_OK) {
    cai_config_close(seed);
    cai_config_close(bootstrap);
    free(scratch);
    return -1;
  }
  rc = options->server != NULL
           ? cai_cli_agent_bootstrap_configuration(bootstrap, startup, &stored,
                                                   error)
           : cai_cli_agent_configuration(bootstrap, seed, options, application,
                                         startup, &stored, error);
  if (rc != CAI_OK) {
    cai_config_close(seed);
    cai_config_close(bootstrap);
    free(scratch);
    return -1;
  }
  cai_config_close(seed);
  memset(scratch, 0, sizeof(*scratch));
  rc = cai_cli_configure_at_with_scratch(argc, argv, options, configuration,
                                         application, startup, error, scratch,
                                         stored, 1, NULL);
  if (*configuration == NULL)
    *configuration = stored;
  cai_config_close(bootstrap);
  free(scratch);
  return rc;
}

int cai_cli_configure_bootstrap_at(int argc, char *const *argv,
                                   cai_cli_options *options,
                                   cai_config **configuration,
                                   const cai_app_config *application,
                                   const cai_config_context *startup,
                                   cai_error *error) {
  cai_cli_configure_at_scratch *scratch = calloc(1U, sizeof(*scratch));
  cai_config *bootstrap = NULL, *host = NULL;
  int rc;
  *configuration = NULL;
  if (scratch == NULL)
    return nomem(error, "allocate bootstrap configuration");
  rc = cai_cli_configure_at_with_scratch(argc, argv, options, &bootstrap,
                                         application, startup, error, scratch,
                                         NULL, 1, NULL);
  if (rc == 1) {
    if (cai_cli_agent_bootstrap_configuration(bootstrap, startup, &host,
                                              error) != CAI_OK)
      rc = -1;
    else {
      memset(scratch, 0, sizeof(*scratch));
      rc = cai_cli_configure_at_with_scratch(argc, argv, options, configuration,
                                             application, startup, error,
                                             scratch, host, 1, NULL);
      if (*configuration == NULL)
        *configuration = host;
    }
    cai_config_close(bootstrap);
  } else
    *configuration = bootstrap;
  free(scratch);
  return rc;
}

int cai_cli_agent_source_configuration(const char *file, const char *directory,
                                       cai_environment *environment,
                                       cai_config **out, cai_error *error) {
  cai_config_context context;
  int rc;
  context.directory = directory;
  context.environment = environment;
  rc = app_schema(&context, out, error);
  if (rc < 0)
    return error->code;
  rc = CAI_OK;
  if (file != NULL) {
    cai_source *source = NULL;
    FILE *stream = NULL;
    struct stat status;
    int fd = open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0 || fstat(fd, &status) != 0 || !S_ISREG(status.st_mode))
      rc = cai_cli_error(
          error, CAI_ERR_INVALID,
          "source config.ini must be a regular file without symlinks");
    if (rc == CAI_OK && (stream = fdopen(fd, "rb")) == NULL)
      rc = cai_cli_error(error, CAI_ERR_TRANSPORT, "open source configuration");
    if (stream == NULL && fd >= 0)
      close(fd);
    if (rc == CAI_OK)
      rc = cai_source_file(stream, 1, &source, error);
    if (stream != NULL && source == NULL)
      fclose(stream);
    if (rc == CAI_OK)
      rc = cai_config_load(*out, source, file, error);
    cai_source_close(source);
  }
  if (rc != CAI_OK) {
    cai_config_close(*out);
    *out = NULL;
  }
  return rc;
}

int cai_cli_configure(int argc, char *const *argv, cai_cli_options *options,
                      cai_config **configuration,
                      const cai_app_config *application, cai_error *error) {
  return cai_cli_configure_at(argc, argv, options, configuration, application,
                              NULL, error);
}
