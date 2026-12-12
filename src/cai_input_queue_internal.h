#ifndef CAI_INPUT_QUEUE_INTERNAL_H
#define CAI_INPUT_QUEUE_INTERNAL_H
#include <cai/input_queue.h>
/** Owner-only check for steering awaiting a request boundary. */
int cai_input_queue_has_steering(const cai_input_queue *queue);
/** One admission path: receipt lookup precedes authorization, and denied
 * mutations retain a normal durable rejected receipt without their payload. */
int cai_input_queue_admit(cai_input_queue_client *client,
                          const cai_input_request *request,
                          int (*authorize)(void *, cai_error *), void *context,
                          cai_input_result *result, cai_error *error);
/** New owner recovery releases crashed editors without consuming request IDs.
 */
int cai_input_queue_release_orphans(cai_input_queue *, cai_error *);
/** Transfer a quiescent runtime receiver without replacing its queue, clients,
 * edit tokens, pending entries or observations. Owner-thread only. */
int cai_input_queue_rebind(cai_input_queue *, void *previous, void *next,
                           cai_error *);
#endif
