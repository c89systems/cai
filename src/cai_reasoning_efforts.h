#ifndef CAI_REASONING_EFFORTS_H
#define CAI_REASONING_EFFORTS_H

#include <cai/cai.h>

/* In increasing order for set_reasoning. Model catalogs narrow this list. */
#define CAI_EFFORTS(SEP)                                                       \
  CAI_REASONING_EFFORT_NONE SEP CAI_REASONING_EFFORT_MINIMAL SEP               \
      CAI_REASONING_EFFORT_LOW SEP CAI_REASONING_EFFORT_MEDIUM SEP             \
          CAI_REASONING_EFFORT_HIGH SEP CAI_REASONING_EFFORT_XHIGH SEP         \
              CAI_REASONING_EFFORT_MAX SEP CAI_REASONING_EFFORT_ULTRA SEP      \
                  CAI_REASONING_EFFORT_PERSISTENT
#define CAI_EFFORT_COMMA ,
#define CAI_EFFORT_VALUES CAI_EFFORTS(CAI_EFFORT_COMMA)
#define CAI_EFFORT_CHOICES CAI_EFFORTS("|")

#endif
