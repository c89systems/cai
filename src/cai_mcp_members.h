#ifndef CAI_MCP_MEMBERS_H
#define CAI_MCP_MEMBERS_H

#include "cai_internal.h"

/* Bounded metadata objects with application-defined property names. The
 * ordinary MCP request and result streams do not go through this parser. */
typedef struct cai_mcp_member {
  char *key;
  const lonejson_json_value *value;
} cai_mcp_member;

typedef struct cai_mcp_members {
  cai_mcp_member *entries;
  size_t count;
  void *storage;
} cai_mcp_members;

int cai_mcp_members_open(const lonejson_spooled *, size_t max_members,
                         cai_mcp_members *, cai_error *);
const lonejson_json_value *cai_mcp_member_get(const cai_mcp_members *,
                                              const char *);
void cai_mcp_members_close(cai_mcp_members *);
int cai_mcp_member_spool(const lonejson_json_value *, lonejson_spooled *,
                         cai_error *);
int cai_mcp_member_string(const lonejson_json_value *, char **, cai_error *);
lonejson_read_result cai_mcp_member_read(void *, unsigned char *, size_t);

int cai_mcp_elicitation_destination(const char *, char **, cai_error *);

#endif
