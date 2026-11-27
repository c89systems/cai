#ifndef CAI_CLI_INPUT_WIRE_H
#define CAI_CLI_INPUT_WIRE_H
#include "image_wire.h"
#include "pty_wire.h"
#include "typing.h"
#include <cai/app_client.h>
#include <cai/protocol.h>
#define CAI_CLI_INPUT_TEXT_MAX 66048U
#define CAI_CLI_COMMANDS_CHUNK 1536U
int cai_cli_app_client_open_browser(const cai_app_client_config *, uint64_t,
                                    int terminal, cai_app_client **,
                                    cai_error *);
typedef enum cai_cli_input_result_kind {
  CAI_CLI_INPUT_RECEIPT = 0,
  CAI_CLI_INPUT_BIND_REJECTED,
  CAI_CLI_INPUT_RESET,
  CAI_CLI_INPUT_CONTROL_RESULT,
  CAI_CLI_INPUT_HISTORY_RESULT,
  CAI_CLI_INPUT_SHELL_RESULT
} cai_cli_input_result_kind;
typedef struct cai_cli_input_wire_message {
  cai_protocol_header header;
  cai_input_request request;
  cai_input_observation observation;
  unsigned long long producer;
  const char *session;
  const char *agent;
  unsigned long long delivery_after;
  int managed_delivery;
  int select_session;
  cai_app_shell_request shell;
  cai_cli_pty_frame pty;
  cai_cli_image_frame image;
  cai_cli_typing typing;
  const char *type_text;
  const void *commands;
  size_t commands_length;
  int commands_reset;
  cai_cli_input_result_kind category;
} cai_cli_input_wire_message;
typedef struct cai_cli_input_wire_decoder cai_cli_input_wire_decoder;
int cai_cli_input_wire_decoder_open(cai_cli_input_wire_decoder **, cai_error *);
/* A complete borrowed command/row is returned only after COMPLETE; valid until
 * the next HEADER or close. Holds one bounded input string, never a snapshot.
 */
int cai_cli_input_wire_decode(cai_cli_input_wire_decoder *,
                              const cai_protocol_event *,
                              const cai_cli_input_wire_message **, cai_error *);
void cai_cli_input_wire_decoder_close(cai_cli_input_wire_decoder *);
typedef struct cai_cli_input_wire_output {
  void *context;
  int (*begin)(void *, const cai_protocol_header *, uint32_t, cai_error *);
  int (*write)(void *, const c89cbor_token *, cai_error *);
  int (*end)(void *, cai_error *);
} cai_cli_input_wire_output;
/* Synchronously emit fields, without gathering/serializing a value to size it.
 * Borrowed input strings must remain valid through this call. */
int cai_cli_input_wire_write(const cai_cli_input_wire_output *,
                             const cai_cli_input_wire_message *, cai_error *);
typedef int (*cai_cli_commands_fn)(void *, int reset, const void *, size_t,
                                   cai_error *);
/** Subscribe once per attachment, independently of the session binding. */
int cai_cli_app_client_commands(cai_app_client *, cai_cli_commands_fn, void *,
                                cai_error *);
typedef int (*cai_cli_typing_fn)(void *, const cai_cli_typing *, const char *,
                                 cai_error *);
/** Subscribe to the owner's settings and browser composer handoffs. */
int cai_cli_app_client_typing(cai_app_client *, cai_cli_typing_fn, void *,
                              cai_error *);
typedef int (*cai_cli_draft_fn)(void *, uint64_t request, const char *,
                                cai_error *);
/** Install the receiver for private replacement drafts. NULL text settles a
 * command that could not produce a draft. */
void cai_cli_app_client_draft(cai_app_client *, cai_cli_draft_fn, void *);
#endif
