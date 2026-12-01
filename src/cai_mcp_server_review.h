#ifndef CAI_MCP_SERVER_REVIEW_H
#define CAI_MCP_SERVER_REVIEW_H

#include "cai_internal.h"
#include <cai/mcp.h>

typedef struct cai_mcp_review_engine cai_mcp_review_engine;
typedef struct cai_mcp_review_round {
  const lonejson_spooled *rpc_id;
  const lonejson_json_value *state;
  const lonejson_json_value *answers;
  cai_sink *sink;
  int sent;
} cai_mcp_review_round;
int cai_mcp_review_engine_open(cai_mcp_tool_review_fn,
                               cai_mcp_review_identity_fn, void *, long,
                               cai_mcp_review_engine **, cai_error *);
void cai_mcp_review_engine_close(cai_mcp_review_engine *);
int cai_mcp_review_capabilities(const lonejson_json_value *, unsigned int *,
                                cai_error *);
int cai_mcp_review_run(cai_mcp_review_engine *, const cai_mcp_http_request *,
                       const char *session, unsigned int capabilities,
                       cai_sink *sse_body, const char *name,
                       lonejson_spooled *arguments, cai_mcp_review_round *,
                       cai_error *);
int cai_mcp_review_receive(cai_mcp_review_engine *,
                           const cai_mcp_http_request *, const char *session,
                           const lonejson_spooled *id,
                           const lonejson_spooled *result,
                           const lonejson_spooled *remote_error, cai_error *);

void cai_mcp_review_session_close(cai_mcp_review_engine *, const char *);

#endif
