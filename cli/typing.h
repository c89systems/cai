/** @file Timing shared by the native and browser Softline adapters. */
#ifndef CAI_CLI_TYPING_H
#define CAI_CLI_TYPING_H

#define CAI_CLI_TYPING_DEFAULT "0:50:1:q"
#define CAI_CLI_TYPING_MAX_MS 2147483647UL
#define CAI_CLI_TYPING_FORMAT "START_S:PACE_MS:ENTER_S:q|s"

typedef struct cai_cli_typing {
  unsigned long start_ms, pace_ms, enter_ms;
  int steer;
} cai_cli_typing;

/** Parse a complete profile. On failure the previous value is preserved. */
int cai_cli_typing_parse(const char *, cai_cli_typing *);

#endif
