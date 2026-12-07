#include "app_internal.h"
#include "options.h"
#include "typing.h"
#include <stdio.h>
#include <string.h>

static const cai_app_option agent_options[] = {
    {"--use", 'u', CAI_APP_STRING, "NAME",
     "Select a stored agent independently of session history", 0, 0},
    {"--instruction", 'i', CAI_APP_STRING, "TEXT",
     "Submit a prompt (repeatable)", 1, 0},
    {"--goal", 'g', CAI_APP_STRING, "TEXT", "Start or replace a durable goal",
     0, 0},
    {"--non-interactive", 'n', CAI_APP_FLAG, NULL, "Run supplied work and exit",
     0, 0},
    {"--build", '\0', CAI_APP_OPTIONAL_STRING, "DIR",
     "Create fresh agent source (default cwd) or copy with --use NAME", 0, 0},
    {"--make", '\0', CAI_APP_OPTIONAL_STRING, "DIR",
     "Publish an agent source directory (default cwd)", 0, 0},
    {"--dump-agent", '\0', CAI_APP_STRING, "NAME",
     "Export a stored agent into NAME/", 0, 0},
    {"--dump-agents", '\0', CAI_APP_OPTIONAL_STRING, "DIR",
     "Export stored agents (default agents/)", 0, 0},
    {"--edit-agent", '\0', CAI_APP_STRING, "NAME",
     "Edit agent configuration and instructions in private temporary files", 0,
     0},
    {"--include-credentials", '\0', CAI_APP_FLAG, NULL,
     "Include API keys and MCP client credentials in agent exports or edits", 0,
     0},
    {"--identity", '\0', CAI_APP_STRING, "TEXT", "Visible agent identity", 0,
     0},
    {"--agents-md", '\0', CAI_APP_STRING, "PATH", "Global AGENTS.md path", 0,
     0},
    {"--codex-agents-md", '\0', CAI_APP_FLAG, NULL,
     "Load Codex global and ancestor AGENTS.md", 0, 1},
    {"--add-developer-instructions", 'I', CAI_APP_STRING, "TEXT",
     "Append developer instructions", 0, 0},
    {"--developer-instructions", 'z', CAI_APP_STRING, "FILE",
     "Replace the initial agent's base instructions (not inherited)", 0, 0},
    {"--dump-developer-instructions", 'd', CAI_APP_STRING, "DIR",
     "Dump resolved base agent/reviewer instructions without connecting", 0, 0},
    {"--dump-system-prompts", '\0', CAI_APP_OPTIONAL_STRING, "DIR",
     "Export the built-in base-instruction catalog (default prompts/)", 0, 0},
    {"--chart-instructions", '\0', CAI_APP_FLAG, NULL,
     "Include the on-request libmdf chart guide (default on)", 0, 1},
    {"--subagent-steering", '\0', CAI_APP_FLAG, NULL,
     "Steer foreground child; off queues parent (default on)", 0, 1}};

static const cai_app_option session_options[] = {
    {"--directory", 'C', CAI_APP_STRING, "DIR", "Change to DIR before starting",
     0, 0},
    {"--new", 'N', CAI_APP_FLAG, NULL, "Start a new session", 0, 0},
    {"--temp", '\0', CAI_APP_FLAG, NULL,
     "Disposable cache workspace and private session history", 0, 1},
    {"--resume", 'R', CAI_APP_OPTIONAL_STRING, "ID|NUMBER",
     "List directory sessions or resume an ID/list number", 0, 0},
    {"--list", 'l', CAI_APP_FLAG, NULL,
     "List sessions in the current directory", 0, 0},
    {"--list-all", 'L', CAI_APP_FLAG, NULL,
     "List sessions in all directories of the configured store", 0, 0},
    {"--delete", 'D', CAI_APP_OPTIONAL_STRING, "ID",
     "List deletable directory sessions or delete an exact store-wide ID", 0,
     0},
    {"--all", '\0', CAI_APP_FLAG, NULL,
     "All workspaces with -l/-R/-D listings; all servers with -X", 0, 0},
    {"--export", '\0', CAI_APP_STRING, "ID",
     "Export resumable JSONL and Markdown", 0, 0},
    {"--export-out", '\0', CAI_APP_STRING, "BASENAME",
     "Export path: .md/.jsonl selects one format; other names get both", 0, 0},
    {"--export-dir", '\0', CAI_APP_STRING, "DIR",
     "Export root (default application data/exports)", 0, 0},
    {"--import", '\0', CAI_APP_STRING, "FILE",
     "Import JSONL as a new session and exit", 0, 0},
    {"--replay-turns", '\0', CAI_APP_INTEGER, "N",
     "Console replay turns (default 10; 0 none; -1 all)", 0, 0},
    {"--conversation-retention-days", '\0', CAI_APP_INTEGER, "N",
     "Whole session expiry since last update (default 30; 0 disables)", 0, 0},
};

static const cai_app_option model_options[] = {
    {"--provider", 'p', CAI_APP_STRING, "NAME",
     "siwc|chatgpt|openai|openrouter|berget|custom", 0, 0},
    {"--model", 'm', CAI_APP_STRING, "ID",
     "Model (provider default if omitted)", 0, 0},
    {"--endpoint", '\0', CAI_APP_STRING, "URL", "Custom provider API base URL",
     0, 0},
    {"--api-key-env", '\0', CAI_APP_STRING, "NAME",
     "Custom API key variable (default application-prefix + API_KEY)", 0, 0},
    {"--model-metadata", '\0', CAI_APP_STRING, "FILE",
     "Provider model metadata JSON", 0, 0},
    {"--service-tier", '\0', CAI_APP_STRING, "NAME",
     "Provider routing tier (see /tier list)", 0, 0},
    {"--reasoning-effort", 'r', CAI_APP_STRING, "LEVEL",
     "none|minimal|low|medium|high|xhigh|max|ultra", 0, 0},
    {"--reasoning-summary", '\0', CAI_APP_STRING, "MODE",
     "none|auto|concise|detailed (default concise)", 0, 0},
    {"--reasoning-tool", '\0', CAI_APP_FLAG, NULL,
     "Model-controlled normal/high effort (default off)", 0, 1},
    {"--normal-reasoning-effort", '\0', CAI_APP_STRING, "LEVEL",
     "Normal tool mapping (default medium)", 0, 0},
    {"--high-reasoning-effort", '\0', CAI_APP_STRING, "LEVEL",
     "High tool mapping (default high)", 0, 0},
    {"--capacity-retry", '\0', CAI_APP_FLAG, NULL,
     "Retry model capacity errors up to 10 times (default on)", 0, 1}};

static const cai_app_option login_options[] = {
    {"--login", '\0', CAI_APP_FLAG, NULL,
     "Sign in for the selected agent; --yes replaces a reusable login", 0, 0},
    {"--export-login", '\0', CAI_APP_FLAG, NULL,
     "Write the selected agent's login as PEM to stdout", 0, 0},
    {"--import-login", '\0', CAI_APP_STRING, "PEMFILE|-",
     "Import a PEM login from a file or stdin for the selected agent", 0, 0},
    {"--auth-json", 'a', CAI_APP_STRING, "PATH",
     "Explicit Codex auth file for inference, apps, or login export", 0, 0},
    {"--from-auth-json", '\0', CAI_APP_STRING, "FILE",
     "Import ChatGPT login state when publishing an agent", 0, 0}};

static const cai_app_option review_options[] = {
    {"--review", '\0', CAI_APP_FLAG, "[uncommitted]",
     "Review Git default branch, or uncommitted changes; exit", 0, 0},
    {"--review-and-fix", '\0', CAI_APP_FLAG, "[uncommitted]",
     "Loop review/fix until clean against Git default branch or uncommitted", 0,
     0},
    {"--base", '\0', CAI_APP_STRING, "REF", "Review changes against REF", 0, 0},
    {"--out", 'o', CAI_APP_STRING, "FILE", "Write review findings to FILE", 0,
     0},
    {"--output-type", 'T', CAI_APP_STRING, "TYPE",
     "Review findings: markdown|json", 0, 0},
    {"--review-subagent", '\0', CAI_APP_FLAG, NULL,
     "Built-in reviewer (default on)", 0, 1},
    {"--review-model", '\0', CAI_APP_STRING, "ID", "Model for review children",
     0, 0},
    {"--review-reasoning-effort", '\0', CAI_APP_STRING, "LEVEL",
     "Reasoning effort for review children", 0, 0},
    {"--review-reasoning-summary", '\0', CAI_APP_STRING, "MODE",
     "Reasoning summaries for review children", 0, 0},
    {"--review-and-fix-tool", '\0', CAI_APP_FLAG, NULL,
     "Model review/fix loop tool (default off; requires explicit loop request)",
     0, 1}};

static const cai_app_option tool_options[] = {
    {"--mcp", '\0', CAI_APP_FLAG, NULL,
     "Configured HTTP MCP servers (default on)", 0, 1},
    {"--plugins", '\0', CAI_APP_FLAG, NULL,
     "Hot-load custom tool packages (default on)", 0, 1},
    {"--tools-dir", '\0', CAI_APP_STRING, "DIR",
     "Global tool packages (default application data/tools)", 0, 0},
    {"--workspace-tools-dir", '\0', CAI_APP_STRING, "DIR",
     "Workspace tool packages (default .program_name/tools)", 0, 0},
    {"--read-file", '\0', CAI_APP_FLAG, NULL, "File reading (default on)", 0,
     1},
    {"--list-files", '\0', CAI_APP_FLAG, NULL, "File listing (default on)", 0,
     1},
    {"--apply-patch", '\0', CAI_APP_FLAG, NULL,
     "Workspace patching (default on)", 0, 1},
    {"--view-image", '\0', CAI_APP_FLAG, NULL, "Image inspection (default on)",
     0, 1},
    {"--image-generation", '\0', CAI_APP_FLAG, NULL,
     "Hosted image generation (default on)", 0, 1},
    {"--web-search", '\0', CAI_APP_FLAG, NULL,
     "Hosted Responses search (default on)", 0, 1},
    {"--searxng", '\0', CAI_APP_FLAG, NULL, "Local search tool (default off)",
     0, 1},
    {"--searxng-url", '\0', CAI_APP_STRING, "URL",
     "Search base (default http://127.0.0.1:8888)", 0, 0},
    {"--revgeo", '\0', CAI_APP_FLAG, NULL, "Reverse geocoding (default off)", 0,
     1},
    {"--revgeo-url", '\0', CAI_APP_STRING, "URL",
     "Reverse geocoding provider base URL", 0, 0},
    {"--context", '\0', CAI_APP_FLAG, NULL,
     "Shared searchable context tools (default on)", 0, 1},
    {"--context-export", '\0', CAI_APP_STRING, "DIR",
     "Export all shared context as files and metadata without inference", 0, 0},
    {"--goals", '\0', CAI_APP_FLAG, NULL, "Goal tools (default on)", 0, 1},
    {"--skills", '\0', CAI_APP_FLAG, NULL,
     "Skill discovery and reading (default on)", 0, 1},
    {"--skills-dir", '\0', CAI_APP_STRING, "DIR", "Global skills directory", 0,
     0},
    {"--install-skill", '\0', CAI_APP_STRING, "DIR",
     "Install a SKILL.md package and exit", 0, 0},
    {"--todo", '\0', CAI_APP_FLAG, NULL, "Encrypted kanban tool (default off)",
     0, 1},
    {"--todo-layout", '\0', CAI_APP_STRING, "board|list",
     "Kanban display layout (default board)", 0, 0},
    {"--board", '\0', CAI_APP_STRING, "NAME",
     "Kanban board (default: default; requires --todo)", 0, 0}};

static const cai_app_option terminal_options[] = {
    {"--terminal", '\0', CAI_APP_FLAG, NULL, "Terminal tools (default on)", 0,
     1},
    {"--yolo", 'y', CAI_APP_FLAG, NULL,
     "Disable local sandbox restrictions (default off)", 0, 1},
    {"--terminal-network", '\0', CAI_APP_STRING, "off|full",
     "Network access for sandboxed Linux commands (default off)", 0, 0},
    {"--foreground", '\0', CAI_APP_FLAG, NULL,
     "Wait for command completion or cancellation", 0, 1},
    {"--background", '\0', CAI_APP_FLAG, NULL,
     "Enable command yielding (default; --no-background blocks)", 0, 1},
    {"--yield-time-ms", '\0', CAI_APP_INTEGER, "MS",
     "Command yield interval, 0 blocks (default 10000)", 0, 0},
    {"--shell-context", '\0', CAI_APP_FLAG, NULL,
     "Share !COMMAND results (not /shell, !sh)", 0, 1},
    {"--shell-context-max-lines", '\0', CAI_APP_INTEGER, "N",
     "Retain last N lines (default 5000)", 0, 0},
    {"--shell-context-max-bytes", '\0', CAI_APP_INTEGER, "N",
     "Bound retained text (default 4194304)", 0, 0}};

static const cai_app_option chrome_options[] = {
    {"--chrome", '\0', CAI_APP_FLAG, NULL,
     "Chrome extension tools (default on)", 0, 1},
    {"--chrome-socket", '\0', CAI_APP_STRING, "PATH",
     "Select a connected Chrome host", 0, 0},
    {"--chrome-setup", '\0', CAI_APP_FLAG, NULL,
     "Register this application as Chrome native host and exit", 0, 0},
    {"--chrome-remove", '\0', CAI_APP_FLAG, NULL,
     "Unregister and stop this application's Chrome native hosts", 0, 0},
    {"--chrome-manifest", '\0', CAI_APP_STRING, "FILE",
     "Alternate native-host registration path", 0, 0}};

static const cai_app_option server_options[] = {
    {"--server", 's', CAI_APP_STRING, "SELECTOR",
     "Attach to an existing workspace by name, path or stable ID", 0, 0},
    {"--headless", 'x', CAI_APP_FLAG, NULL,
     "Run a persistent workspace server in the foreground (executable mode)", 0,
     0},
    {"--terminate-headless", 'X', CAI_APP_FLAG, NULL,
     "Stop this directory's workspace server through its socket", 0, 0},
    {"--workspace-name", '\0', CAI_APP_STRING, "NAME",
     "Assign a unique discovery name when starting a workspace server", 0, 0},
    {"--persist", '\0', CAI_APP_FLAG, NULL,
     "Keep a workspace server after its last client leaves (headless default)",
     0, 1},
    {"--web", '\0', CAI_APP_FLAG, NULL,
     "Start a Web UI on a new workspace server or require one when attaching",
     0, 0},
    {"--web-port", '\0', CAI_APP_INTEGER, "PORT",
     "Set or require the loopback Web UI port (0 accepts any port)", 0, 0},
    {"--disable-tui-shell", '\0', CAI_APP_FLAG, NULL,
     "Disable terminal frontend shells on the workspace owner", 0, 0},
    {"--browser-shell", '\0', CAI_APP_FLAG, NULL,
     "Allow browser shells on the workspace owner (default off)", 0, 1}};

static const cai_app_option message_options[] = {
    {"--messaging", '\0', CAI_APP_FLAG, NULL,
     "Shared Pouch session messaging (default off)", 0, 1},
    {"--queue", 'q', CAI_APP_STRING, "NAME", "Destination for --message", 0, 0},
    {"--message", 'M', CAI_APP_STRING, "TEXT",
     "Send standalone message and exit", 0, 0},
    {"--message-queue", '\0', CAI_APP_STRING, "NAME",
     "Full mailbox name (default allocated from workspace components)", 0, 0},
    {"--autoqueue", '\0', CAI_APP_FLAG, NULL,
     "TUI auto-approval of incoming prompts (default off)", 0, 1},
    {"--message-ack-timeout-ms", '\0', CAI_APP_INTEGER, "MS",
     "Delivery ACK deadline (default 300000)", 0, 0},
    {"--message-delay-seconds", '\0', CAI_APP_INTEGER, "SECONDS",
     "Outgoing message delay; positive schedules without ACK (default 0)", 0,
     0}};

static const cai_app_option network_options[] = {
    {"--prompt-listener", '\0', CAI_APP_STRING, "ADDRESS",
     "Receive TCP prompts in the TUI, or in the browser with --headless", 0, 0},
    {"--prompt-advertise", '\0', CAI_APP_STRING, "ADDRESS",
     "Advertise this usable TCP reply endpoint instead of the bind address", 0,
     0},
    {"--proto", '\0', CAI_APP_STRING, "tcpv4|tcpv6",
     "TCP address family (default tcpv4, omitted host is loopback)", 0, 0},
    {"--feed-tcp", '\0', CAI_APP_STRING, "ADDRESS",
     "Raw stdin-to-TCP utility; bypass configuration and agent startup", 0, 0},
    {"--network-tools", '\0', CAI_APP_FLAG, NULL,
     "Enable registry discovery and frontend TCP prompt tools (default off)", 0,
     1},
    {"--event-multicast", '\0', CAI_APP_OPTIONAL_STRING, "GROUP:PORT",
     "Publish journal JSONL; bare flag allocates a CAI multicast group", 0, 0},
    {"--event-multicast-base", '\0', CAI_APP_STRING, "GROUP",
     "First automatic group (239.193.89.1)", 0, 0},
    {"--event-multicast-count", '\0', CAI_APP_INTEGER, "COUNT",
     "Automatic group count (254)", 0, 0},
    {"--event-multicast-port", '\0', CAI_APP_INTEGER, "PORT",
     "Automatic multicast port (49189)", 0, 0},
    {"--ip-multicast-if", '\0', CAI_APP_STRING, "INTERFACE",
     "Multicast interface name or IPv4 address", 0, 0},
    {"--ip-multicast-ttl", '\0', CAI_APP_INTEGER, "HOPS",
     "Multicast TTL/IPv6 hop limit (1)", 0, 0},
    {"--disable-multicast-loop", '\0', CAI_APP_FLAG, NULL,
     "Disable multicast loopback (default false)", 0, 1},
    {"--disable-event-stream-listener", '\0', CAI_APP_FLAG, NULL,
     "Disable the on-demand multicast receive tool (default enabled)", 0, 1}};

static const cai_app_option display_options[] = {
    {"--banner", '\0', CAI_APP_FLAG, NULL,
     "Show the application's interactive banner and introduction (default on)",
     0, 1},
    {"--utc", '\0', CAI_APP_FLAG, NULL,
     "Show DTG timestamps in UTC instead of local time", 0, 1},
    {"--theme", 't', CAI_APP_STRING, "NAME|SOFTLINE:LIBMDF",
     "Prompt/Markdown themes (default default:default)", 0, 0},
    {"--list-themes", '\0', CAI_APP_FLAG, NULL,
     "List softline themes, pairings and libmdf themes", 0, 0},
    {"--theme-offset", '\0', CAI_APP_INTEGER, "N",
     "Parent libmdf theme rotation (default 0; signed)", 0, 0},
    {"--subagent-theme-offset", '\0', CAI_APP_INTEGER, "N",
     "Child theme rotation from parent (default 0; signed)", 0, 0},
    {"--review-theme-offset", '\0', CAI_APP_INTEGER, "N",
     "Review theme rotation from parent (default 1; signed)", 0, 0},
    {"--status-fields", '\0', CAI_APP_STRING, "FIELDS",
     "Status order (" CAI_CLI_STATUS_DEFAULT_FIELDS "); default "
     "expands it",
     0, 0},
    {"--tool-output", '\0', CAI_APP_STRING, "MODE",
     "Tool previews: compact|full (interactive default compact)", 0, 0},
    {"--type-settings", '\0', CAI_APP_STRING, "PROFILE",
     "Set the TUI typing profile (default " CAI_CLI_TYPING_DEFAULT ")", 0, 0},
    {"--remote-type-settings", '\0', CAI_APP_STRING, "PROFILE",
     "Set the owner's browser typing profile (default " CAI_CLI_TYPING_DEFAULT
     ")",
     0, 0},
    {"--prompt-history-limit", '\0', CAI_APP_INTEGER, "COUNT",
     "Prompt recall/storage cap (default 200; 0 disables recall/recording)", 0,
     0},
    {"--image-max-bytes", '\0', CAI_APP_INTEGER, "BYTES",
     "Set the owner clipboard image size limit (0 selects 10 MiB)", 0, 0},
    {"--prefer-native-pager", '\0', CAI_APP_FLAG, NULL,
     "Use libmdf for log paging instead of trying less first", 0, 1}};

static const cai_app_option config_options[] = {
    {"--config", 'c', CAI_APP_STRING, "FILE",
     "Select bootstrap/initial agent INI", 0, 0},
    {"--dump-config", '\0', CAI_APP_OPTIONAL_STRING, "FILE",
     "Dump commented defaults to FILE, or stdout if omitted", 0, 0},
    {"--no-config", '\0', CAI_APP_FLAG, NULL, "Skip configuration and creation",
     0, 0},
    {"--home", '\0', CAI_APP_STRING, "DIR",
     "Unified application home; individual path overrides take precedence", 0,
     0},
    {"--config-dir", '\0', CAI_APP_STRING, "DIR",
     "Global agent config directory", 0, 0},
    {"--state-dir", '\0', CAI_APP_STRING, "VALUE",
     "Override state-dir (otherwise derived from application defaults)", 0, 0},
    {"--cache-dir", '\0', CAI_APP_STRING, "VALUE",
     "Override cache-dir (otherwise derived from application defaults)", 0, 0},
    {"--data-dir", '\0', CAI_APP_STRING, "VALUE",
     "Override data-dir (otherwise derived from application defaults)", 0, 0},
    {"--runtime-dir", '\0', CAI_APP_STRING, "DIR",
     "Override runtime files directory (including Chrome sockets)", 0, 0},
    {"--clipboard-dir", '\0', CAI_APP_STRING, "VALUE",
     "Override clipboard-dir (otherwise derived from application defaults)", 0,
     0},
    {"--log-dir", '\0', CAI_APP_STRING, "VALUE",
     "Override log-dir (otherwise derived from application defaults)", 0, 0}};

static const cai_app_option store_options[] = {
    {"--lockd", '\0', CAI_APP_STRING, "ENDPOINT",
     "Storage endpoint (default state_dir/pouch)", 0, 0},
    {"--lockd-client-pem", '\0', CAI_APP_STRING, "FILE",
     "Remote lockd mTLS PEM bundle", 0, 0},
    {"--pouch-key-file", '\0', CAI_APP_STRING, "VALUE",
     "Override pouch-key-file (otherwise derived from application defaults)", 0,
     0},
    {"--disable-compression", '\0', CAI_APP_FLAG, NULL,
     "Disable Pouch compression (default: zlib enabled)", 0, 0},
    {"--sessions-store", '\0', CAI_APP_STRING, "NAME",
     "Named session store (default default)", 0, 0},
    {"--agents-store", '\0', CAI_APP_STRING, "NAME",
     "Named store for agents and their logins (default default)", 0, 0},
    {"--messaging-store", '\0', CAI_APP_STRING, "NAME",
     "Named messaging store (default default)", 0, 0},
    {"--context-store", '\0', CAI_APP_STRING, "NAME",
     "Named context store (default inherits session store)", 0, 0},
    {"--namespace-prefix", '\0', CAI_APP_STRING, "VALUE",
     "Override namespace-prefix (otherwise derived from application defaults)",
     0, 0},
    {"--sessions-namespace", '\0', CAI_APP_STRING, "VALUE",
     "Override sessions-namespace (otherwise derived from application "
     "defaults)",
     0, 0},
    {"--scopes-namespace", '\0', CAI_APP_STRING, "VALUE",
     "Override scopes-namespace (otherwise derived from application defaults)",
     0, 0},
    {"--todo-namespace", '\0', CAI_APP_STRING, "VALUE",
     "Override todo-namespace (otherwise derived from application defaults)", 0,
     0},
    {"--messages-namespace", '\0', CAI_APP_STRING, "VALUE",
     "Override messages-namespace (otherwise derived from application "
     "defaults)",
     0, 0},
    {"--context-namespace", '\0', CAI_APP_STRING, "NAME",
     "Shared context namespace (default namespace-prefix.context)", 0, 0},
    {"--queue-prefix", '\0', CAI_APP_STRING, "VALUE",
     "Override queue-prefix (otherwise derived from application defaults)", 0,
     0}};

static const cai_app_option general_options[] = {
    {"--yes", '\0', CAI_APP_FLAG, NULL,
     "Approve the workspace and confirm replacements or temp cleanup", 0, 0},
    {"--force", 'f', CAI_APP_FLAG, NULL, "Alias for --yes", 0, 0},
    {"--insecure", 'k', CAI_APP_FLAG, NULL,
     "Allow credentials over HTTP/WS, skip TLS checks and bypass workspace "
     "approval",
     0, 1},
    {"--verbose", 'v', CAI_APP_COUNTER, NULL,
     "Print runtime events (repeat for sequences)", 1, 0},
    {"--help", 'h', CAI_APP_FLAG, NULL, "Show this help", 0, 0},
    {"--version", '\0', CAI_APP_FLAG, NULL, "Show version", 0, 0}};

static const struct help_section {
  const char *title;
  const cai_app_option *options;
  size_t count;
} sections[] = {
#define SECTION(title, options)                                                \
  {title, options, sizeof(options) / sizeof(options[0])}
    SECTION("Agent", agent_options),
    SECTION("Workspace and sessions", session_options),
    SECTION("Providers and models", model_options),
    SECTION("Login and credentials", login_options),
    SECTION("Reviews", review_options),
    SECTION("Tools", tool_options),
    SECTION("Terminal and sandbox", terminal_options),
    SECTION("Chrome", chrome_options),
    SECTION("Workspace server and Web UI", server_options),
    SECTION("Messaging", message_options),
    SECTION("Network and discovery", network_options),
    SECTION("Display", display_options),
    SECTION("Configuration and paths", config_options),
    SECTION("Storage", store_options),
    SECTION("General", general_options),
#undef SECTION
};

size_t cai_cli_help_count(void) {
  size_t i, count = 0U;
  for (i = 0U; i < sizeof(sections) / sizeof(sections[0]); ++i)
    count += sections[i].count;
  return count;
}

const cai_app_option *cai_cli_help_at(size_t index) {
  size_t i;
  for (i = 0U; i < sizeof(sections) / sizeof(sections[0]); ++i) {
    if (index < sections[i].count)
      return &sections[i].options[index];
    index -= sections[i].count;
  }
  return NULL;
}
static int text(cai_sink *sink, const char *value, cai_error *error) {
  return cai_sink_write(sink, value, strlen(value), error);
}

static int write_option(cai_sink *sink, const cai_app_option *o,
                        const char *environment_prefix, cai_error *error) {
  char flags[128], row[640], description[256];
  if (o->short_flag)
    snprintf(flags, sizeof(flags), "-%c, %s%s%s%s%s", o->short_flag,
             o->long_flag, o->argument ? " " : "",
             o->type == CAI_APP_OPTIONAL_STRING ? "[" : "",
             o->argument ? o->argument : "",
             o->type == CAI_APP_OPTIONAL_STRING ? "]" : "");
  else
    snprintf(
        flags, sizeof(flags), "    %s%s%s%s%s%s", o->negatable ? "--[no-]" : "",
        o->negatable ? o->long_flag + 2 : o->long_flag, o->argument ? " " : "",
        o->type == CAI_APP_OPTIONAL_STRING ? "[" : "",
        o->argument ? o->argument : "",
        o->type == CAI_APP_OPTIONAL_STRING ? "]" : "");
  if (strcmp(o->long_flag, "--api-key-env") == 0) {
    snprintf(description, sizeof(description),
             "Custom API key variable (default %sAPI_KEY)", environment_prefix);
    snprintf(row, sizeof(row), "  %-40s %s\n", flags, description);
  } else
    snprintf(row, sizeof(row), "  %-40s %s\n", flags, o->description);
  return text(sink, row, error);
}

int cai_cli_help_write(const char *name, const char *program,
                       const char *environment_prefix, cai_sink *sink,
                       cai_error *error) {
  size_t i, j;
  int rc;
  rc = text(sink, name, error);
  if (rc == CAI_OK)
    rc = text(sink,
              " and libcai Copyright (C) 2026 C89 Systems AB "
              "https://c89.systems\n\nUsage: ",
              error);
  if (rc == CAI_OK)
    rc = text(sink, program, error);
  if (rc == CAI_OK)
    rc = text(
        sink,
        " [options]\n\nStart the coding agent in the workspace directory. The "
        "newest session resumes\nautomatically; use --new to start a "
        "fresh one. In the prompt, /resume\nlists sessions for this "
        "directory and /resume N opens entry N.\n\n",
        error);
  for (i = 0U; rc == CAI_OK && i < sizeof(sections) / sizeof(sections[0]);
       ++i) {
    const struct help_section *section = &sections[i];
    if (i != 0U)
      rc = text(sink, "\n", error);
    if (rc == CAI_OK)
      rc = text(sink, section->title, error);
    if (rc == CAI_OK)
      rc = text(sink, "\n", error);
    for (j = 0U; rc == CAI_OK && j < section->count; ++j)
      rc = write_option(sink, &section->options[j], environment_prefix, error);
  }
  return rc;
}
int cai_cli_help_print(const char *name, const char *program,
                       const char *environment_prefix) {
  cai_sink *sink = NULL;
  int rc = cai_sink_stdout(&sink, NULL);
  if (rc == CAI_OK)
    rc = cai_cli_help_write(name, program, environment_prefix, sink, NULL);
  cai_sink_close(sink);
  return rc;
}
