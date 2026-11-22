/** @file Private owner-side image storage, using one bounded wire chunk. */
#ifndef CAI_CLI_IMAGE_UPLOAD_H
#define CAI_CLI_IMAGE_UPLOAD_H
#include "image_wire.h"
typedef struct cai_cli_image_upload cai_cli_image_upload;
int cai_cli_image_upload_begin(const char *directory, size_t limit,
                               const cai_cli_image_frame *,
                               cai_cli_image_upload **, cai_error *);
int cai_cli_image_upload_write(cai_cli_image_upload *,
                               const cai_cli_image_frame *, cai_error *);
/** Publish and borrow the absolute path until close. */
int cai_cli_image_upload_finish(cai_cli_image_upload *, uint64_t, const char **,
                                cai_error *);
void cai_cli_image_upload_close(cai_cli_image_upload *);
#endif
