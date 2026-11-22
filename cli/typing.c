#include "typing.h"
#include <stddef.h>
#include <string.h>

int cai_cli_typing_parse(const char *text, cai_cli_typing *out) {
  cai_cli_typing selected;
  unsigned long *fields[3];
  size_t i;
  fields[0] = &selected.start_ms;
  fields[1] = &selected.pace_ms;
  fields[2] = &selected.enter_ms;
  if (text == NULL)
    text = CAI_CLI_TYPING_DEFAULT;
  text += strspn(text, " \t");
  for (i = 0U; i < 3U; ++i) {
    unsigned long multiplier = i == 1U ? 1UL : 1000UL;
    unsigned long max = CAI_CLI_TYPING_MAX_MS / multiplier;
    unsigned long value = 0UL;
    if (*text < '0' || *text > '9')
      return 0;
    do {
      unsigned long digit = (unsigned long)(*text++ - '0');
      if (value > (max - digit) / 10UL)
        return 0;
      value = value * 10UL + digit;
    } while (*text >= '0' && *text <= '9');
    if (*text++ != ':')
      return 0;
    *fields[i] = value * multiplier;
  }
  if (*text != 'q' && *text != 's')
    return 0;
  selected.steer = *text++ == 's';
  if (text[strspn(text, " \t")] != '\0')
    return 0;
  *out = selected;
  return 1;
}
