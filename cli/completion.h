#ifndef CAI_CLI_COMPLETION_H
#define CAI_CLI_COMPLETION_H
#include <cai/app_catalog.h>
#include <softline/softline.h>

/* The controller supplies names; the frontend owns editor interaction. Names
 * include their trigger, and emit/context are borrowed for this call only. */
typedef int (*cai_cli_completion_catalog_fn)(void *context, char trigger,
                                             sl_completion_emit_t emit,
                                             void *emit_context);
typedef struct cai_cli_completions {
  const char *workspace;
  cai_cli_completion_catalog_fn catalog;
  void *context;
} cai_cli_completions;

typedef struct cai_cli_completion_names {
  char **names;
  size_t count, capacity;
  uint64_t session;
} cai_cli_completion_names;
typedef struct cai_cli_setting_completions {
  cai_cli_completion_names models, reasoning;
} cai_cli_setting_completions;

/** Apply a model or reasoning catalog row. Names become selectable at END. */
int cai_cli_setting_completions_update(cai_cli_setting_completions *,
                                       const cai_app_catalog_event *,
                                       cai_error *);
/** Visit the loaded argument candidates for the slash completion provider. */
int cai_cli_setting_completions_emit(const cai_cli_setting_completions *,
                                     uint64_t session, sl_completion_emit_t,
                                     void *);
void cai_cli_setting_completions_cleanup(cai_cli_setting_completions *);

/* Keep the workspace and callback context alive until the editor is closed.
 * Files are resolved one directory at a time, never by recursively scanning.
 * Queries catalog('$') once for availability before registering providers;
 * no skill names are retained here. An empty catalog leaves '$' literal.
 */
int cai_cli_completions_open(cai_cli_completions *completions, sl_t *editor,
                             const char *workspace,
                             cai_cli_completion_catalog_fn catalog,
                             void *context);
/** Valid printable UTF-8, without decoded C0/C1/DEL controls. Shared by file
 * names and remote completion labels; bytes are never terminal escapes. */
int cai_cli_completion_printable(const char *text);
/** Keep shell shortcuts literal on either frontend. */
int cai_cli_completion_allowed(const char *draft, char trigger);
/** Resolve one directory of candidates. Workspace-only resolution refuses
 * absolute paths, parent components and symlink traversal. */
int cai_cli_completion_files(const char *workspace, const char *prefix,
                             int workspace_only, sl_completion_emit_t, void *);
#endif
