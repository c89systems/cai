#define _GNU_SOURCE
#include "image_upload.h"
#include "error.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

struct cai_cli_image_upload {
  char *path;
  int fd, jpeg, published;
  uint64_t size, expected, limit;
  unsigned char signature[8];
};

void cai_cli_image_upload_close(cai_cli_image_upload *upload) {
  if (upload == NULL)
    return;
  if (upload->fd >= 0)
    close(upload->fd);
  if (upload->path != NULL && !upload->published && upload->fd >= 0)
    (void)unlink(upload->path);
  free(upload->path);
  free(upload);
}

int cai_cli_image_upload_begin(const char *directory, size_t limit,
                               const cai_cli_image_frame *frame,
                               cai_cli_image_upload **out, cai_error *error) {
  cai_cli_image_upload *upload;
  size_t path_length;
  int jpeg = frame->length == 10U && !memcmp(frame->data, "image/jpeg", 10U);
  if (!jpeg && (frame->length != 9U || memcmp(frame->data, "image/png", 9U)))
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "Only PNG and JPEG images are supported");
  if (directory == NULL || directory[0] != '/')
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "Owner clipboard directory is unavailable");
  if (frame->offset > limit)
    return cai_cli_error(error, CAI_ERR_LIMIT,
                         "Image exceeds the workspace upload limit");
  upload = calloc(1U, sizeof(*upload));
  if (upload == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM,
                         "Allocate workspace image upload");
  upload->fd = -1;
  upload->expected = frame->offset;
  upload->limit = limit;
  upload->jpeg = jpeg;
  path_length = strlen(directory) + 32U;
  upload->path = malloc(path_length);
  if (upload->path == NULL) {
    cai_cli_image_upload_close(upload);
    return cai_cli_error(error, CAI_ERR_NOMEM, "Allocate workspace image path");
  }
  snprintf(upload->path, path_length, "%s/XXXXXX.%s.part", directory,
           jpeg ? "jpeg" : "png");
  upload->fd = mkostemps(upload->path, jpeg ? 10 : 9, O_CLOEXEC);
  if (upload->fd < 0) {
    cai_cli_image_upload_close(upload);
    return cai_cli_error(error, CAI_ERR_TRANSPORT,
                         "Create private workspace image");
  }
  *out = upload;
  return CAI_OK;
}

int cai_cli_image_upload_write(cai_cli_image_upload *upload,
                               const cai_cli_image_frame *frame,
                               cai_error *error) {
  const char *data = frame->data;
  size_t length = frame->length;
  if (frame->offset != upload->size || length == 0U ||
      length > upload->limit - upload->size ||
      (upload->expected && length > upload->expected - upload->size))
    return cai_cli_error(error, CAI_ERR_LIMIT,
                         "Invalid image offset or size limit");
  if (upload->size < sizeof(upload->signature)) {
    size_t prefix = sizeof(upload->signature) - (size_t)upload->size;
    if (prefix > length)
      prefix = length;
    memcpy(upload->signature + (size_t)upload->size, data, prefix);
  }
  while (length > 0U) {
    ssize_t written = write(upload->fd, data, length);
    if (written < 0 && errno == EINTR)
      continue;
    if (written <= 0)
      return cai_cli_error(error, CAI_ERR_TRANSPORT, "Write workspace image");
    data += written;
    length -= (size_t)written;
  }
  upload->size += frame->length;
  return CAI_OK;
}

int cai_cli_image_upload_finish(cai_cli_image_upload *upload, uint64_t size,
                                const char **path, cai_error *error) {
  static const unsigned char png[] = {137, 80, 78, 71, 13, 10, 26, 10};
  static const unsigned char jpeg[] = {255, 216, 255};
  const unsigned char *signature = upload->jpeg ? jpeg : png;
  size_t signature_length = upload->jpeg ? sizeof(jpeg) : sizeof(png);
  size_t path_length = strlen(upload->path) - 5U;
  char *destination;
  if (size != upload->size || size < signature_length ||
      (upload->expected && size != upload->expected) ||
      memcmp(upload->signature, signature, signature_length))
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "Image length or PNG/JPEG signature does not match");
  destination = strndup(upload->path, path_length);
  if (destination == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "Allocate published image path");
  if (link(upload->path, destination) != 0) {
    free(destination);
    return cai_cli_error(error, CAI_ERR_TRANSPORT, "Publish workspace image");
  }
  (void)unlink(upload->path);
  free(upload->path);
  upload->path = destination;
  upload->published = 1;
  *path = destination;
  return CAI_OK;
}
