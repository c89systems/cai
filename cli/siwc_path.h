/* SIWC credentials are local to the application host and selected agent. */
#ifndef CAI_CLI_SIWC_PATH_H
#define CAI_CLI_SIWC_PATH_H

#include "error.h"
#include "options.h"

int cai_cli_siwc_paths(const char *state_dir, const char *agent,
                       char **credential, char **host, cai_error *error);
int cai_cli_siwc_credential(const cai_cli_options *options,
                            const char *state_dir, char **path,
                            cai_error *error);

#endif
