/* SIWC credentials are local to the application host and selected agent. */
#ifndef CAI_CLI_SIWC_PATH_H
#define CAI_CLI_SIWC_PATH_H

#include "error.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cai_cli_siwc_paths(const char *state_dir, const char *agent,
                              char **credential, char **host,
                              cai_error *error) {
  size_t file_size, host_size;
  char *file, *identity;

  *credential = NULL;
  if (host != NULL)
    *host = NULL;
  if (agent == NULL)
    agent = "default";
  if (state_dir == NULL || state_dir[0] != '/' || agent[0] == '\0' ||
      strspn(agent, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz012345"
                    "6789._-") != strlen(agent))
    return cai_cli_error(error, CAI_ERR_INVALID,
                         "invalid state path or agent for SIWC");
  file_size = strlen(state_dir) + strlen(agent) + sizeof("/siwc/.json");
  host_size = strlen(state_dir) + sizeof("/siwc/host-id");
  file = malloc(file_size);
  identity = host != NULL ? malloc(host_size) : NULL;
  if (file == NULL || (host != NULL && identity == NULL)) {
    free(file);
    free(identity);
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate SIWC state paths");
  }
  snprintf(file, file_size, "%s/siwc/%s.json", state_dir, agent);
  *credential = file;
  if (host != NULL) {
    snprintf(identity, host_size, "%s/siwc/host-id", state_dir);
    *host = identity;
  }
  return CAI_OK;
}

#endif
