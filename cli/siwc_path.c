#define _POSIX_C_SOURCE 200809L
#include "siwc_path.h"
#include "agents.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int cai_cli_siwc_host_path(const char *state_dir, char **host,
                           cai_error *error) {
  size_t size;
  *host = NULL;
  if (state_dir == NULL || state_dir[0] != '/')
    return cai_cli_error(error, CAI_ERR_INVALID, "invalid SIWC state path");
  size = strlen(state_dir) + sizeof("/siwc/host-id");
  *host = malloc(size);
  if (*host == NULL)
    return cai_cli_error(error, CAI_ERR_NOMEM, "allocate SIWC host ID path");
  snprintf(*host, size, "%s/siwc/host-id", state_dir);
  return CAI_OK;
}

int cai_cli_siwc_credential(cai_config *configuration,
                            const cai_cli_options *options, cai_error *error) {
  const char *agent = options->source_agent_name != NULL
                          ? options->source_agent_name
                          : "default";
  int present;
  int rc = cai_cli_agent_configuration_has_login(configuration, agent, "siwc",
                                                 &present, error);
  if (rc == CAI_OK && !present) {
    char message[320];
    int explicit = options->agent_use != NULL || options->resume_id != NULL ||
                   options->new_session || options->temporary ||
                   options->review || options->review_and_fix;
    snprintf(message, sizeof(message),
             "Agent '%s' has no SIWC login. Run %s%s%s%s --login", agent,
             options->program_name, explicit ? " --use " : "",
             explicit ? agent : "",
             options->provider_explicit ? " --provider siwc" : "");
    return cai_cli_error(error, CAI_ERR_INVALID, message);
  }
  return rc;
}
