#ifndef CAI_CLI_FORM_WIRE_H
#define CAI_CLI_FORM_WIRE_H

#include "input_wire.h"
#include <cai/app_client.h>

#define CAI_CLI_FORM_CHUNK 4096U
#define CAI_CLI_FORM_DOCUMENT_MAX (1024U * 1024U)

typedef enum cai_cli_form_operation {
  CAI_CLI_FORM_SUBSCRIBE = 0,
  CAI_CLI_FORM_SHOW_BEGIN,
  CAI_CLI_FORM_SHOW_DATA,
  CAI_CLI_FORM_SHOW_END,
  CAI_CLI_FORM_ANSWER_BEGIN,
  CAI_CLI_FORM_ANSWER_DATA,
  CAI_CLI_FORM_ANSWER_END,
  CAI_CLI_FORM_DISMISS,
  CAI_CLI_FORM_ERROR
} cai_cli_form_operation;

/* SHOW and ANSWER are bounded JSON documents. DATA uses a byte offset as
 * sequence, and END repeats the total. ERROR uses sequence as the field index
 * plus one, or zero for a form-wide error. Bytes need not end on UTF-8
 * boundaries. The decoder owns one frame only, through the callback. */
typedef struct cai_cli_form_frame {
  cai_protocol_header header;
  cai_cli_form_operation operation;
  const void *data;
  size_t length;
} cai_cli_form_frame;

typedef struct cai_cli_form_decoder cai_cli_form_decoder;
typedef int (*cai_cli_form_receiver)(void *, const cai_cli_form_frame *,
                                     cai_error *);

typedef struct cai_cli_form_document {
  cai_protocol_header header;
  char *data;
  size_t used, capacity;
} cai_cli_form_document;

void cai_cli_form_document_clear(cai_cli_form_document *);
int cai_cli_form_document_read(cai_cli_form_document *,
                               const cai_cli_form_frame *,
                               cai_cli_form_operation first, cai_error *);
int cai_cli_form_document_send(cai_cli_form_receiver, void *,
                               const cai_protocol_header *,
                               cai_cli_form_operation first, const void *,
                               size_t, cai_error *);

int cai_cli_form_wire_write(const cai_cli_input_wire_output *,
                            const cai_cli_form_frame *, cai_error *);
int cai_cli_form_decoder_open(cai_cli_form_decoder **, cai_error *);
void cai_cli_form_decoder_close(cai_cli_form_decoder *);
int cai_cli_form_decode(cai_cli_form_decoder *, const cai_protocol_event *,
                        const cai_cli_form_frame **, cai_error *);

int cai_cli_app_client_form_subscribe(cai_app_client *, cai_cli_form_receiver,
                                      void *, cai_error *);
int cai_cli_app_client_form_write(cai_app_client *, const cai_cli_form_frame *,
                                  cai_error *);

#endif
