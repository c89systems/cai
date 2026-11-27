#ifndef CAI_CLI_CONFIG_PATCH_H
#define CAI_CLI_CONFIG_PATCH_H

#include <cai/cai.h>

typedef struct cai_cli_config_text {
  char *data;
  size_t length, capacity;
} cai_cli_config_text;

int cai_cli_config_text_sink(cai_cli_config_text *, cai_sink **, cai_error *);
int cai_cli_config_text_source(const cai_cli_config_text *, cai_source **,
                               cai_error *);
int cai_cli_config_text_take_source(cai_cli_config_text *, cai_source **,
                                    cai_error *);
int cai_cli_config_text_read(cai_cli_config_text *, cai_source *, cai_error *);

/* The patch stores only altered lines, anchored to the generated INI. The
 * masked copy supplies a display projection for changed credential lines. */
int cai_cli_config_patch_write(const cai_cli_config_text *defaults,
                               const cai_cli_config_text *edited,
                               const cai_cli_config_text *masked, cai_sink *,
                               cai_error *);
int cai_cli_config_patch_apply(const cai_cli_config_text *defaults,
                               const cai_cli_config_text *patch, int editing,
                               cai_cli_config_text *full,
                               cai_cli_config_text *masked, cai_error *);
/* Reuse the private bytes of lines unchanged in the editor's projection. */
int cai_cli_config_patch_edit(const cai_cli_config_text *full,
                              const cai_cli_config_text *shown,
                              const cai_cli_config_text *edited,
                              cai_cli_config_text *out, cai_error *);
/* Preserve prior credential masking when a reference was removed or the
 * schema changed. A reformatted assignment keeps its masking in that scope. */
int cai_cli_config_patch_mask(const cai_cli_config_text *old_full,
                              const cai_cli_config_text *old_mask,
                              const cai_cli_config_text *full,
                              const cai_cli_config_text *mask,
                              cai_cli_config_text *out, cai_error *);
/* Give a copy its canonical name while retaining its configuration text. */
int cai_cli_config_copy_name(cai_cli_config_text *, const char *name,
                             cai_error *);
#endif
