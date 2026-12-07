#ifndef CAI_CLI_FORM_JSON_H
#define CAI_CLI_FORM_JSON_H

#include "form_wire.h"
#include <cai/mcp.h>
#include <lonejson.h>

typedef struct cai_cli_form_packet {
  char *source, *message, *url, *url_host;
  lonejson_uint64 action;
  int has_action;
  int confirmation;
  lonejson_json_value raw;
  lonejson_spooled data;
  lonejson *runtime;
} cai_cli_form_packet;

int cai_cli_form_offer_json(const char *source,
                            const cai_mcp_elicitation_request *,
                            cai_cli_form_document *, cai_error *);
int cai_cli_form_confirm_json(const char *source, const char *message,
                              cai_cli_form_document *, cai_error *);
#define CAI_CLI_PROVIDER_TRADEOFF                                              \
  "The new provider will receive portable conversation history, including "    \
  "messages and tool results. Continuation IDs, encrypted reasoning and "      \
  "provider-owned compaction do not carry over."
int cai_cli_form_answer_json(cai_mcp_elicitation_action,
                             const lonejson_spooled *, cai_cli_form_document *,
                             cai_error *);
int cai_cli_form_packet_open(const char *, size_t, cai_cli_form_packet *,
                             cai_error *);
void cai_cli_form_packet_close(cai_cli_form_packet *);
lonejson_status cai_cli_form_spool_append(void *, const void *, size_t,
                                          lonejson_error *);

#endif
