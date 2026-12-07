#define _POSIX_C_SOURCE 200809L
#include "siwc_path.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int cai_cli_siwc_paths(const char *state_dir, const char *agent,
                       char **credential, char **host, cai_error *error) {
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

/* Check absence before starting a new owner. The SDK validates the record
 * itself when the owner opens it. */
int cai_cli_siwc_credential(const cai_cli_options *options,
                            const char *state_dir, char **path,
                            cai_error *error) {
  const char *agent = options->source_agent_name != NULL
                          ? options->source_agent_name
                          : "default";
  struct stat status;
  int rc = cai_cli_siwc_paths(state_dir, agent, path, NULL, error);
  if (rc == CAI_OK && lstat(*path, &status) != 0 && errno == ENOENT) {
    char message[320];
    int explicit = options->agent_use != NULL || options->resume_id != NULL ||
                   options->new_session || options->temporary ||
                   options->review || options->review_and_fix;
    snprintf(message, sizeof(message),
             "Agent '%s' has no SIWC login. Run %s%s%s%s --login", agent,
             options->program_name, explicit ? " --use " : "",
             explicit ? agent : "",
             options->provider_explicit ? " --provider siwc" : "");
    free(*path);
    *path = NULL;
    return cai_cli_error(error, CAI_ERR_INVALID, message);
  }
  return rc;
}
