#include "prompt_receipt.h"
#include "input_wire.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>

/** Softline simulation and the queue receive the same text alphabet. The UTF-8
 * validator already checked multibyte boundaries before this scan. */
static int prompt_text(const unsigned char *bytes, size_t length) {
  size_t i;
  for (i = 0U; i < length; ++i) {
    unsigned char byte = bytes[i];
    if ((byte < ' ' && byte != '\n' && byte != '\t') || byte == 0x7fU ||
        (byte == 0xc2U && i + 1U < length && bytes[i + 1U] < 0xa0U))
      return 0;
  }
  return 1;
}

int cai_cli_prompt_receipt_begin(cai_cli_prompt_receipt *receipt,
                                 cai_net *peer) {
  receipt->text = malloc(CAI_CLI_INPUT_TEXT_MAX + 1U);
  if (receipt->text == NULL)
    return -1;
  receipt->text[0] = '\0';
  receipt->peer = peer;
  return 0;
}

int cai_cli_prompt_receipt_read(cai_cli_prompt_receipt *receipt,
                                const char **error) {
  unsigned char bytes[4096];
  ssize_t count = recv(cai_net_fd(receipt->peer), bytes, sizeof(bytes), 0);
  if (count < 0) {
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)
      return 0;
    *error = "TCP prompt receive failed; partial input discarded.";
    return -1;
  }
  if (count == 0) {
    if (!cai_utf8_complete(&receipt->utf8)) {
      *error = "TCP prompt rejected: incomplete UTF-8 character.";
      return -1;
    }
    if (!prompt_text((const unsigned char *)receipt->text, receipt->length)) {
      *error = "TCP prompt rejected: unsupported control character.";
      return -1;
    }
    return 1;
  }
  if ((size_t)count > CAI_CLI_INPUT_TEXT_MAX - receipt->length ||
      memchr(bytes, 0, (size_t)count) != NULL ||
      !cai_utf8_feed(&receipt->utf8, bytes, (size_t)count)) {
    *error = "TCP prompt rejected: invalid UTF-8, NUL or prompt size limit.";
    return -1;
  }
  memcpy(receipt->text + receipt->length, bytes, (size_t)count);
  receipt->length += (size_t)count;
  receipt->text[receipt->length] = '\0';
  return 0;
}

void cai_cli_prompt_receipt_close(cai_cli_prompt_receipt *receipt,
                                  int aborting) {
  cai_net_close(receipt->peer, aborting);
  free(receipt->text);
  memset(receipt, 0, sizeof(*receipt));
}
