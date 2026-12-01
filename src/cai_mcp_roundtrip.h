#ifndef CAI_MCP_ROUNDTRIP_H
#define CAI_MCP_ROUNDTRIP_H

#include "cai_mcp_members.h"
#include <cai/mcp.h>

#define CAI_MCP_META_VERSION "io.modelcontextprotocol/protocolVersion"
#define CAI_MCP_META_CLIENT "io.modelcontextprotocol/clientInfo"
#define CAI_MCP_META_CAPS "io.modelcontextprotocol/clientCapabilities"
#define CAI_MCP_META_SERVER "io.modelcontextprotocol/serverInfo"
#define CAI_MCP_ROUND_METADATA_MAX (1024U * 1024U)

typedef struct cai_mcp_round_request {
  char *method;
  char *name;
  cai_mcp_members params;
  cai_mcp_members meta;
} cai_mcp_round_request;

typedef struct cai_mcp_round_reply {
  lonejson_spooled state;
  lonejson_spooled answers;
} cai_mcp_round_reply;

const char *cai_mcp_round_target_key(const char *method);
int cai_mcp_round_capture_state(const lonejson_json_value *, lonejson_spooled *,
                                cai_error *);
int cai_mcp_round_complete_response(const lonejson_spooled *, cai_error *);
int cai_mcp_round_header(const char *text, char **encoded, cai_error *error);
int cai_mcp_round_request_open(const lonejson_spooled *request,
                               cai_mcp_round_request *out, cai_error *error);
void cai_mcp_round_request_close(cai_mcp_round_request *request);
void cai_mcp_round_reply_close(cai_mcp_round_reply *reply);
int cai_mcp_round_write_request(const cai_mcp_round_request *request,
                                const char *client, const char *version,
                                unsigned int modes, long long id,
                                const cai_mcp_round_reply *reply,
                                lonejson_spooled *out, cai_error *error);
lonejson_status cai_mcp_round_write_meta(lonejson_writer *, const char *,
                                         const char *, unsigned int, long long,
                                         const cai_mcp_members *,
                                         lonejson_error *);
lonejson_status cai_mcp_round_write_answer_fields(lonejson_writer *,
                                                  const cai_mcp_round_reply *,
                                                  lonejson_error *);
#endif
