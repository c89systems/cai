/** @file agents.h
 * Stored-agent configuration, bootstrap ownership and metadata-only session
 * selection. Inference, login and frontend state belong to their adapters.
 */
#ifndef CAI_CLI_AGENTS_H
#define CAI_CLI_AGENTS_H
#include "log.h"
#include "options.h"

#include <cai/app_types.h>
#include <cai/config.h>

const char *cai_cli_agent_configuration_provider(const cai_config *, int *,
                                                 const char **, const char **);
void cai_cli_agent_configuration_select_provider(cai_config *, const char *);

/** Host-owned fields needed before opening a repository. Never stored as
 * agent behavior, and never accepted from an agent's configuration attachment.
 */
int cai_cli_agent_bootstrap_field(const char *section, const char *key);
/** Project host settings for a pure attachment without opening any store.
 * Agent seed entries never become requirements on an existing backend. */
int cai_cli_agent_bootstrap_configuration(const cai_config *bootstrap,
                                          const cai_config_context *startup,
                                          cai_config **out, cai_error *error);
/** Load or atomically seed default. The returned configuration owns a shared
 * repository reference until close, allowing session/auth roles to reuse it. */
int cai_cli_agent_configuration(cai_config *bootstrap, cai_config *seed,
                                const cai_cli_options *options,
                                const cai_app_config *application,
                                const cai_config_context *startup,
                                cai_config **out, cai_error *error);
/** Copy selected provenance for parent journal commits. Returns zero for
 * ordinary configurations without a stored definition. */
int cai_cli_agent_configuration_identity(cai_config *, char name[65],
                                         char revision[21]);
/** Bootstrap-file identity for owner compatibility; bundled resource origins
 * resolve agent paths and must not identify the workspace server. */
const char *cai_cli_agent_configuration_bootstrap_origin(const cai_config *);
/** Explicit host overrides and bootstrap fields constrain attachment. Stored
 * agent capabilities are selected by the owner, never attachment requirements.
 */
int cai_cli_agent_configuration_requirement(const cai_config *, const char *,
                                            const char *);
/** Resolve another definition against the owner's captured bootstrap/seed.
 * No disk configuration reread and no session selection occurs. */
int cai_cli_agent_configuration_select(cai_config *, const char *name,
                                       const cai_cli_options *,
                                       const cai_app_config *,
                                       const cai_config_context *,
                                       cai_config **, cai_error *);
/** Retain the bootstrap logger so the store and runtime share one live sink. */
cai_cli_log *cai_cli_agent_configuration_log(cai_config *, int interactive);
int cai_cli_siwc_credential(cai_config *, const cai_cli_options *, cai_error *);
int cai_cli_agent_configuration_has_login(cai_config *, const char *agent,
                                          const char *key, int *, cai_error *);
/** End preflight storage ownership before an executable forks. Configuration
 * strings remain valid. Also used after a native controller stops, before
 * any frontend-only cleanup confirmation. */
void cai_cli_agent_configuration_detach(cai_config *configuration);
/** Editable package config with documented defaults and optional secrets. */
int cai_cli_agent_configuration_export(cai_config *, const char *name,
                                       int include_credentials, int editing,
                                       cai_sink *, cai_error *);
int cai_cli_agent_configuration_additions(cai_config *, const char *known,
                                          int globals, cai_sink *, cai_error *);
#endif
