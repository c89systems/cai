#include "diagnostic.h"
#include "commands.h"
#include "error.h"
#include <stdio.h>
#include <string.h>

int cai_cli_execution_diagnostic(const cai_execution_record *record, int review,
                                 cai_cli_diagnostic *diagnostic) {
  const char *kind = record->kind;
  const char *title;
  review =
      review ||
      (record->subagent != NULL && strcmp(record->subagent, "review") == 0) ||
      (record->parent_call_id != NULL &&
       cai_cli_manual_review_call(record->parent_call_id));
  diagnostic->standalone = 0;
  diagnostic->heading[0] = '\0';
  if (strcmp(kind, "turn.failed") == 0) {
    int security =
        record->field == NULL && (strcmp(record->data, "cyber_notice") == 0 ||
                                  strcmp(record->data, "cyber_policy") == 0);
    title = security ? "Security notice"
            : review ? "Review failed"
                     : "Turn failed";
    diagnostic->severity = security ? CAI_CLI_WARNING : CAI_CLI_ERROR;
  } else if (strcmp(kind, "command.failed") == 0) {
    title = "ERROR: command failed";
    diagnostic->severity = CAI_CLI_ERROR;
  } else {
    diagnostic->standalone = 1;
    if (strcmp(kind, "request.retry") == 0) {
      title = "Request retry";
      diagnostic->severity = CAI_CLI_WARNING;
    } else if (strcmp(kind, "turn.cancelled") == 0) {
      title = review ? "WARN: Review stopped." : "WARN: Turn stopped.";
      diagnostic->severity = CAI_CLI_WARNING;
    } else if (strcmp(kind, "compaction.started") == 0) {
      title = "Compacting context";
      diagnostic->severity = CAI_CLI_NOTICE;
    } else if (strcmp(kind, "compaction.completed") == 0) {
      title = "Context compacted";
      diagnostic->severity = CAI_CLI_NOTICE;
    } else
      return 0;
  }
  if (record->offset == 0U &&
      (record->field == NULL || diagnostic->standalone)) {
    if (record->http_status >= 400)
      snprintf(diagnostic->heading, sizeof(diagnostic->heading),
               "%s (HTTP %lld)", title, record->http_status);
    else
      snprintf(diagnostic->heading, sizeof(diagnostic->heading), "%s", title);
  }
  return 1;
}

const char *cai_cli_diagnostic_tone(cai_cli_severity severity) {
  return severity == CAI_CLI_ERROR     ? "error"
         : severity == CAI_CLI_WARNING ? "warning"
                                       : "info";
}

int cai_cli_diagnostic_body(cai_cli_tool_text *body,
                            const cai_execution_record *record,
                            int (*write)(void *, const char *, size_t),
                            void *context, cai_error *error) {
  if (record->field == NULL || record->data[0] == '\0')
    return CAI_OK;
  if (record->offset == 0U && record->final &&
      strcmp(record->field, "message") == 0 &&
      ((record->http_status >= 400 &&
        strcmp(record->data, "OpenAI API request failed") == 0) ||
       (strcmp(record->kind, "command.failed") == 0 &&
        strcmp(record->data, "Command failed.") == 0)))
    return CAI_OK;
  if (record->offset == 0U) {
    const char *label =
        strcmp(record->field, "provider_code") == 0 ? "Provider code\n\n"
        : strcmp(record->field, "request_id") == 0  ? "Request ID\n\n"
                                                    : NULL;
    cai_cli_tool_text_init(body, CAI_TOOL_OUTPUT_FULL, 0U);
    if (label != NULL && write(context, label, strlen(label)) != 0)
      return cai_cli_error(error, CAI_ERR_TRANSPORT, "render diagnostic field");
  }
  return cai_cli_tool_text_write_code(body, record->data, strlen(record->data),
                                      record->final, write, context, error);
}
