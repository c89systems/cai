#ifndef CAI_CLI_DIAGNOSTIC_H
#define CAI_CLI_DIAGNOSTIC_H
#include "tool_result.h"
#include <cai/execution.h>

typedef enum cai_cli_severity {
  CAI_CLI_NOTICE,
  CAI_CLI_WARNING,
  CAI_CLI_ERROR
} cai_cli_severity;

typedef struct cai_cli_diagnostic {
  cai_cli_severity severity;
  int standalone;
  char heading[96];
} cai_cli_diagnostic;

/* Select user-facing outcomes. Attempt and compaction diagnostics are still
 * available in the execution journal. A heading is emitted once per outcome. */
int cai_cli_execution_diagnostic(const cai_execution_record *, int review,
                                 cai_cli_diagnostic *);
const char *cai_cli_diagnostic_tone(cai_cli_severity);
int cai_cli_diagnostic_body(cai_cli_tool_text *, const cai_execution_record *,
                            int (*write)(void *, const char *, size_t), void *,
                            cai_error *);
#endif
