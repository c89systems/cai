/** @file Credit-controlled image transfer over the workspace CBOR boundary. */
#ifndef CAI_CLI_IMAGE_WIRE_H
#define CAI_CLI_IMAGE_WIRE_H
#include <cai/app_client.h>
#define CAI_CLI_IMAGE_CHUNK 16384U
#define CAI_CLI_IMAGE_DEFAULT (10U * 1024U * 1024U)

typedef enum cai_cli_image_operation {
  CAI_CLI_IMAGE_BEGIN,
  CAI_CLI_IMAGE_DATA,
  CAI_CLI_IMAGE_END,
  CAI_CLI_IMAGE_ABORT,
  CAI_CLI_IMAGE_CREDIT,
  CAI_CLI_IMAGE_STORED,
  CAI_CLI_IMAGE_FAILED
} cai_cli_image_operation;

typedef struct cai_cli_image_frame {
  cai_cli_image_operation operation;
  uint64_t offset;
  const char *data;
  size_t length;
} cai_cli_image_frame;

typedef int (*cai_cli_image_receive_fn)(void *, uint64_t,
                                        const cai_cli_image_frame *,
                                        cai_error *);
int cai_cli_app_client_image(cai_app_client *, uint64_t id,
                             const cai_input_scope *,
                             const cai_cli_image_frame *, cai_error *);
void cai_cli_app_client_image_receiver(cai_app_client *,
                                       cai_cli_image_receive_fn, void *);
#endif
