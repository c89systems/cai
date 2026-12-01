#include "form_wire.h"
#include "error.h"
#include <stdlib.h>
#include <string.h>

struct cai_cli_form_decoder {
  cai_cli_form_frame frame;
  unsigned int stage;
  size_t used;
  unsigned char data[CAI_CLI_FORM_CHUNK];
};

static int invalid(cai_error *error) {
  return cai_cli_error(error, CAI_ERR_PROTOCOL, "invalid workspace form frame");
}

static int emit(const cai_cli_input_wire_output *out, c89cbor_type type,
                uint64_t argument, const void *data, size_t length,
                cai_error *error) {
  c89cbor_token token;
  memset(&token, 0, sizeof(token));
  token.type = type;
  token.argument = argument;
  token.data = data;
  token.length = length;
  return out->write(out->context, &token, error);
}

static int valid(const cai_cli_form_frame *frame) {
  if (frame->header.kind != CAI_PROTOCOL_FORM || frame->header.stream != 0U ||
      (int)frame->operation < 0 || frame->operation > CAI_CLI_FORM_ERROR ||
      frame->length > CAI_CLI_FORM_CHUNK)
    return 0;
  if (frame->operation == CAI_CLI_FORM_SUBSCRIBE)
    return frame->header.request == 0U && frame->header.sequence == 0U &&
           frame->length == 0U;
  if (frame->header.request == 0U || frame->header.generation == 0U ||
      frame->header.conversation == 0U ||
      frame->header.sequence > CAI_CLI_FORM_DOCUMENT_MAX)
    return 0;
  switch (frame->operation) {
  case CAI_CLI_FORM_SHOW_BEGIN:
  case CAI_CLI_FORM_ANSWER_BEGIN:
  case CAI_CLI_FORM_DISMISS:
    return frame->header.sequence == 0U && frame->length == 0U;
  case CAI_CLI_FORM_SHOW_DATA:
  case CAI_CLI_FORM_ANSWER_DATA:
    return frame->length != 0U &&
           frame->length <= CAI_CLI_FORM_DOCUMENT_MAX - frame->header.sequence;
  case CAI_CLI_FORM_SHOW_END:
  case CAI_CLI_FORM_ANSWER_END:
    return frame->header.sequence != 0U && frame->length == 0U;
  default:
    return frame->length != 0U && frame->length <= 1024U;
  }
}

int cai_cli_form_wire_write(const cai_cli_input_wire_output *out,
                            const cai_cli_form_frame *frame, cai_error *error) {
  uint32_t size;
  int rc;
  if (out == NULL || frame == NULL || !valid(frame) ||
      (frame->length != 0U && frame->data == NULL))
    return invalid(error);
  size = 2U +
         (frame->length < 24U     ? 1U
          : frame->length <= 255U ? 2U
                                  : 3U) +
         (uint32_t)frame->length;
  rc = out->begin(out->context, &frame->header, size, error);
  if (rc == CAI_OK)
    rc = emit(out, C89CBOR_ARRAY, 2U, NULL, 0U, error);
  if (rc == CAI_OK)
    rc = emit(out, C89CBOR_UINT, frame->operation, NULL, 0U, error);
  if (rc == CAI_OK)
    rc = emit(out, C89CBOR_BYTES, frame->length, NULL, 0U, error);
  if (rc == CAI_OK && frame->length != 0U)
    rc = emit(out, C89CBOR_DATA, 0U, frame->data, frame->length, error);
  if (rc == CAI_OK)
    rc = emit(out, C89CBOR_END, C89CBOR_BYTES, NULL, 0U, error);
  if (rc == CAI_OK)
    rc = emit(out, C89CBOR_END, C89CBOR_ARRAY, NULL, 0U, error);
  return rc == CAI_OK ? out->end(out->context, error) : rc;
}

int cai_cli_form_decoder_open(cai_cli_form_decoder **out, cai_error *error) {
  *out = calloc(1U, sizeof(**out));
  return *out != NULL ? CAI_OK
                      : cai_cli_error(error, CAI_ERR_NOMEM,
                                      "allocate workspace form decoder");
}

void cai_cli_form_decoder_close(cai_cli_form_decoder *decoder) {
  free(decoder);
}

int cai_cli_form_decode(cai_cli_form_decoder *decoder,
                        const cai_protocol_event *event,
                        const cai_cli_form_frame **out, cai_error *error) {
  const c89cbor_token *token = event->token;
  cai_cli_form_frame *frame = &decoder->frame;
  *out = NULL;
  if (event->type == CAI_PROTOCOL_HEADER) {
    memset(frame, 0, sizeof(*frame));
    frame->header = *event->header;
    decoder->stage = 0U;
    decoder->used = 0U;
    return CAI_OK;
  }
  if (event->type == CAI_PROTOCOL_COMPLETE) {
    if (decoder->stage != 5U || !valid(frame))
      return invalid(error);
    frame->data = decoder->data;
    *out = frame;
    return CAI_OK;
  }
  if (token->indefinite)
    return invalid(error);
  switch (decoder->stage) {
  case 0U:
    if (token->type != C89CBOR_ARRAY || token->argument != 2U)
      return invalid(error);
    break;
  case 1U:
    if (token->type != C89CBOR_UINT || token->argument > CAI_CLI_FORM_ERROR)
      return invalid(error);
    frame->operation = (cai_cli_form_operation)token->argument;
    break;
  case 2U:
    if (token->type != C89CBOR_BYTES || token->argument > sizeof(decoder->data))
      return invalid(error);
    frame->length = (size_t)token->argument;
    break;
  case 3U:
    if (token->type == C89CBOR_DATA) {
      if (token->length > frame->length - decoder->used)
        return invalid(error);
      memcpy(decoder->data + decoder->used, token->data, token->length);
      decoder->used += token->length;
      return CAI_OK;
    }
    if (token->type != C89CBOR_END || token->argument != C89CBOR_BYTES ||
        decoder->used != frame->length)
      return invalid(error);
    break;
  case 4U:
    if (token->type != C89CBOR_END || token->argument != C89CBOR_ARRAY)
      return invalid(error);
    break;
  default:
    return invalid(error);
  }
  decoder->stage++;
  return CAI_OK;
}

void cai_cli_form_document_clear(cai_cli_form_document *document) {
  free(document->data);
  memset(document, 0, sizeof(*document));
}

int cai_cli_form_document_read(cai_cli_form_document *document,
                               const cai_cli_form_frame *frame,
                               cai_cli_form_operation first, cai_error *error) {
  const cai_protocol_header *header = &frame->header;
  size_t needed, capacity;
  char *next;
  if (frame->operation == first) {
    cai_cli_form_document_clear(document);
    document->header = *header;
    return CAI_OK;
  }
  if (document->header.request == 0U ||
      document->header.request != header->request ||
      document->header.generation != header->generation ||
      document->header.conversation != header->conversation ||
      document->used != header->sequence)
    return invalid(error);
  if (frame->operation == first + 2)
    return document->used != 0U ? CAI_OK : invalid(error);
  if (frame->operation != first + 1 || frame->length == 0U ||
      frame->length > CAI_CLI_FORM_DOCUMENT_MAX - document->used ||
      memchr(frame->data, '\0', frame->length) != NULL)
    return invalid(error);
  needed = document->used + frame->length + 1U;
  if (needed > document->capacity) {
    capacity = document->capacity != 0U ? document->capacity : 4096U;
    while (capacity < needed && capacity < CAI_CLI_FORM_DOCUMENT_MAX)
      capacity *= 2U;
    if (capacity < needed)
      capacity = needed;
    next = realloc(document->data, capacity);
    if (next == NULL)
      return cai_cli_error(error, CAI_ERR_NOMEM,
                           "allocate workspace form data");
    document->data = next;
    document->capacity = capacity;
  }
  memcpy(document->data + document->used, frame->data, frame->length);
  document->used += frame->length;
  document->data[document->used] = '\0';
  return CAI_OK;
}

int cai_cli_form_document_send(cai_cli_form_receiver send, void *target,
                               const cai_protocol_header *header,
                               cai_cli_form_operation first, const void *data,
                               size_t length, cai_error *error) {
  cai_cli_form_frame frame;
  size_t offset;
  int rc;
  if (length == 0U || data == NULL || length > CAI_CLI_FORM_DOCUMENT_MAX)
    return invalid(error);
  memset(&frame, 0, sizeof(frame));
  frame.header = *header;
  frame.operation = first;
  rc = send(target, &frame, error);
  frame.operation = first + 1;
  for (offset = 0U; rc == CAI_OK && offset < length; offset += frame.length) {
    frame.header.sequence = offset;
    frame.data = (const unsigned char *)data + offset;
    frame.length = length - offset;
    if (frame.length > CAI_CLI_FORM_CHUNK)
      frame.length = CAI_CLI_FORM_CHUNK;
    rc = send(target, &frame, error);
  }
  if (rc == CAI_OK) {
    frame.operation = first + 2;
    frame.header.sequence = length;
    frame.data = NULL;
    frame.length = 0U;
    rc = send(target, &frame, error);
  }
  return rc;
}
