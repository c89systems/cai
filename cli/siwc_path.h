/* SIWC uses a local host ID and credentials in the selected agent store. */
#ifndef CAI_CLI_SIWC_PATH_H
#define CAI_CLI_SIWC_PATH_H

#include "error.h"
#include "options.h"
#include <cai/config.h>

int cai_cli_siwc_host_path(const char *state_dir, char **host,
                           cai_error *error);
int cai_cli_siwc_credential(cai_config *, const cai_cli_options *, cai_error *);

#endif
