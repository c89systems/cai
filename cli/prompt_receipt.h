/** @file One bounded, validated TCP prompt, independent of the editor. */
#ifndef CAI_CLI_PROMPT_RECEIPT_H
#define CAI_CLI_PROMPT_RECEIPT_H
#include <cai/network.h>
#include <cai/utf8.h>

typedef struct cai_cli_prompt_receipt {
  cai_net *peer;
  cai_utf8_state utf8;
  size_t length;
  char *text;
} cai_cli_prompt_receipt;

/** On success the receipt owns the accepted peer. */
int cai_cli_prompt_receipt_begin(cai_cli_prompt_receipt *, cai_net *);
/** Read one bounded chunk. Return 1 at clean EOF, 0 for more input, or
 * -1 with a borrowed diagnostic. The text is usable only at clean EOF. */
int cai_cli_prompt_receipt_read(cai_cli_prompt_receipt *, const char **);
/** Release the socket and text. Safe on an empty receipt. */
void cai_cli_prompt_receipt_close(cai_cli_prompt_receipt *, int);
#endif
