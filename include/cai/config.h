#ifndef CAI_CONFIG_H
#define CAI_CONFIG_H

#include <cai/agent_runtime.h>
#include <cai/cai.h>
#include <cai/environment.h>

#ifdef __cplusplus
extern "C" {
#endif

/** INI values are stored in owned, validated form. Lists repeat their key. */
typedef enum cai_config_type {
  CAI_CONFIG_STRING = 0,
  CAI_CONFIG_BOOL = 1,
  CAI_CONFIG_INTEGER = 2,
  CAI_CONFIG_REAL = 3,
  CAI_CONFIG_STRINGS = 4
} cai_config_type;

#define CAI_CONFIG_PATH 1U
#define CAI_CONFIG_SECRET 2U
#define CAI_CONFIG_SIGNED 4U

/** Declared field. Strings are copied by open; section "" is global.
 * NULL default_value means optional/inherited; choices uses | separators.
 * Path values resolve ~ and file-relative paths only when resolved explicitly.
 * Integer defaults and values must fit signed 64-bit; unsigned fields reject
 * negatives. Real numbers use a dot decimal separator independently of the
 * application's numeric locale. Native field types, choices and ranges
 * remain enforced in extended/selected schemas. Secret values are never
 * included in diagnostics or templates. */
typedef struct cai_config_field {
  const char *section;
  const char *key;
  cai_config_type type;
  const char *default_value;
  const char *description;
  const char *choices;
  unsigned int flags;
} cai_config_field;

typedef struct cai_config cai_config;
/** Explicit construction context. NULL members capture cwd/environment once
 * at open. An explicit directory must be absolute. Environment is retained;
 * directory is copied. Later host cwd/environment changes do not affect it. */
typedef struct cai_config_context {
  const char *directory;
  cai_environment *environment;
} cai_config_context;
/** Receiver for strict INI parsing and settings. Borrowed values remain valid
 * until successful load, set, resolve_path or close. This owner-thread object
 * has no implicit environment, authentication or transport side effects. */
struct cai_config {
  /** Distinct explicitly configured sections, in first-setting order. */
  size_t (*section_count)(const cai_config *self);
  const char *(*section_at)(const cai_config *self, size_t index);
  size_t (*field_count)(const cai_config *self);
  const cai_config_field *(*field_at)(const cai_config *self, size_t index);
  int (*load)(cai_config *self, cai_source *source, const char *origin,
              cai_error *error);
  int (*load_file)(cai_config *self, const char *path, cai_error *error);
  const char *(*get)(const cai_config *self, const char *section,
                     const char *key);
  int (*get_bool)(const cai_config *self, const char *section, const char *key,
                  int fallback);
  long long (*get_integer)(const cai_config *self, const char *section,
                           const char *key, long long fallback);
  double (*get_real)(const cai_config *self, const char *section,
                     const char *key, double fallback);
  const char *const *(*get_list)(const cai_config *self, const char *section,
                                 const char *key, size_t *count);
  int (*resolve_path)(cai_config *self, const char *section, const char *key,
                      const char **out, cai_error *error);
  int (*set_default)(cai_config *self, const char *section, const char *key,
                     const char *value, cai_error *error);
  int (*set)(cai_config *self, const char *section, const char *key,
             const char *value, cai_error *error);
  int (*apply_environment)(const cai_config *self, cai_error *error);
  /** Owned immutable environment result; never modifies the host process. */
  int (*environment)(const cai_config *self, cai_environment **out,
                     cai_error *error);
  int (*write_template)(const cai_config *self, cai_sink *sink,
                        cai_error *error);
  int (*create_template_file)(const cai_config *self, const char *path,
                              cai_error *error);
  int (*apply_client)(const cai_config *self, cai_client_config *out,
                      cai_error *error);
  int (*apply_agent)(const cai_config *self, cai_agent_config *out,
                     cai_error *error);
  int (*apply_runtime)(const cai_config *self, cai_agent_runtime_config *out,
                       cai_error *error);
  int (*apply_terminal)(const cai_config *self, cai_terminal_tool_config *out,
                        cai_error *error);
  /** Close this receiver, including any host-owned lifetime decoration.
   * cai_config_close() dispatches through this method too. */
  void (*close)(cai_config *self);
  void *impl;
};

/** Open with SDK schemas and optional host fields. An extension may override
 * a standard field's template default/description or narrow its choices,
 * retaining its native type/range. NULL choices inherit native choices.
 * Empty open contains no explicit values. No configuration files are read. */
int cai_config_open(const cai_config_field *extensions, size_t count,
                    const cai_config_context *context, cai_config **out,
                    cai_error *error);
/** Open with exactly the supplied fields, copied and validated. Hosts can
 * select supported fields from an SDK receiver's field_at/field_count and add
 * their own declarations. [env] remains available in every schema. */
int cai_config_open_schema(const cai_config_field *fields, size_t count,
                           const cai_config_context *context, cai_config **out,
                           cai_error *error);
/** Independently copy schema defaults, explicit values, source origin and
 * captured environment. Does not resolve paths or retain lifetime decorations.
 * The caller owns the result, which remains valid after closing self. */
int cai_config_clone(const cai_config *self, cai_config **out,
                     cai_error *error);
/** Borrow the captured absolute base directory until close. */
const char *cai_config_directory(const cai_config *self);
/** Last successfully loaded source origin, borrowed until the next successful
 * load or close. NULL before loading; scalar/default/path changes and failed
 * loads preserve it. load_file records the actual selected absolute filename,
 * independently of configured directory paths. NULL self is accepted. */
const char *cai_config_origin(const cai_config *self);
/** Borrow the effective [env]/captured value. Captured values (including empty
 * values) win unless config_env_has_precedence=true. No global getenv call. */
const char *cai_config_getenv(const cai_config *self, const char *name);
/** Produce an owned immutable effective environment, independent of subsequent
 * config mutations/close. Caller releases it with cai_environment_close. */
int cai_config_environment(const cai_config *self, cai_environment **out,
                           cai_error *error);
/** Borrow schema metadata until set_default or close. NULL/out-of-range is
 * accepted and returns zero/NULL. */
size_t cai_config_field_count(const cai_config *self);
/** Borrow explicit section names until load/set/resolve_path/close. Schema
 * sections ending in .* accept named instances, such as mcp.team. Empty
 * example sections have no settings and are omitted. */
size_t cai_config_section_count(const cai_config *self);
const char *cai_config_section_at(const cai_config *self, size_t index);
const cai_config_field *cai_config_field_at(const cai_config *self,
                                            size_t index);
/** Visit explicitly configured keys once, including named sections and [env].
 * Values/list order and field metadata are borrowed only during the callback;
 * field is NULL for [env]. Template defaults are not explicit entries. The
 * callback must not mutate/close self. Its first nonzero result stops traversal
 * and is returned unchanged. No values are logged or copied, including secrets.
 */
typedef int (*cai_config_entry_fn)(void *context, const char *section,
                                   const char *key,
                                   const cai_config_field *field,
                                   const char *const *values, size_t count,
                                   cai_error *error);
int cai_config_visit(const cai_config *, cai_config_entry_fn, void *context,
                     cai_error *error);
/** Credential fields include schema secrets and INI environment values
 * used as API keys. Captured process environment values are never exported. */
int cai_config_is_credential(const cai_config *, const char *section,
                             const char *key);
/** Incrementally read source, borrowing it without closing. Entire-file
 * buffering is avoided; resulting settings are materialized and owned.
 * Failure preserves prior settings. Lines/values are limited to 1 MiB.
 * origin labels diagnostics and supplies the base for relative paths. */
int cai_config_load(cai_config *self, cai_source *source, const char *origin,
                    cai_error *error);
/** Load with the same rules and optionally copy the source to a borrowed sink.
 * Replace explicit credential assignments with commented blank slots. Load
 * first if credential environment references can appear after their values.
 * The parsed configuration keeps their values. Other source text is copied
 * verbatim. A failed load may have written a partial copy to the sink. */
int cai_config_load_redacted(cai_config *self, cai_source *source,
                             const char *origin, cai_sink *redacted,
                             cai_error *error);
/** Copy an editor document to sink, using the saved configuration to mask or
 * fill credential slots. The saved configuration is borrowed and unchanged. */
int cai_config_write_editor(const cai_config *stored, cai_source *document,
                            int include_credentials, cai_sink *, cai_error *);
/** Explicit regular-file read, with the same transaction/origin semantics.
 * Directories, devices and FIFOs are rejected without blocking. */
int cai_config_load_file(cai_config *self, const char *path, cai_error *error);
/** Borrow explicit scalar or last list value, NULL when absent. */
const char *cai_config_get(const cai_config *self, const char *section,
                           const char *key);
/** Borrow list values, valid until mutation/close. Missing returns zero count.
 */
const char *const *cai_config_get_list(const cai_config *self,
                                       const char *section, const char *key,
                                       size_t *count);
/** Validated scalar replacement or list append; no environment changes.
 * Values use the same 1 MiB bound as parsed configuration values. */
int cai_config_set(cai_config *self, const char *section, const char *key,
                   const char *value, cai_error *error);
/** Change only the documented template default, not an explicit setting. */
int cai_config_set_default(cai_config *self, const char *section,
                           const char *key, const char *value,
                           cai_error *error);
/** Typed accessors return supplied fallback for missing fields. */
int cai_config_get_bool(const cai_config *self, const char *section,
                        const char *key, int fallback);
long long cai_config_get_integer(const cai_config *self, const char *section,
                                 const char *key, long long fallback);
double cai_config_get_real(const cai_config *self, const char *section,
                           const char *key, double fallback);
/** Resolve and retain an explicitly supplied path using the effective HOME.
 * Empty/missing resolves to NULL (automatic). Relative paths are based on
 * origin's parent, or captured directory without an absolute filename. */
int cai_config_resolve_path(cai_config *self, const char *section,
                            const char *key, const char **out,
                            cai_error *error);
/** Apply [env] explicitly before worker threads start. Existing variables,
 * including empty values, win unless global config_env_has_precedence=true.
 * Validation/allocation precede changes; failure attempts rollback. Process
 * environment mutation must be serialized by the embedding application. */
int cai_config_apply_environment(const cai_config *self, cai_error *error);
/** Emit documented sections with ## explanatory comments and # commented
 * assignments, never explicit settings or secret values. Defaults come from
 * schema metadata; hosts may resolve automatic paths with set_default.
 * [env] examples never copy live environment values. Globals precede sections
 * even when declared later in the schema. Caller owns sink. */
int cai_config_write_template(const cai_config *self, cai_sink *sink,
                              cai_error *error);
/** Atomically create a missing absolute template filename, mode 0600,
 * creating missing parents mode 0700. Existing files are never replaced. */
int cai_config_create_template_file(const cai_config *self, const char *path,
                                    cai_error *error);
/** Explicit fields overlay caller-initialized records; missing fields and
 * host objects/callbacks are preserved. Strings/lists borrow the config.
 * Resolve declared paths explicitly before applying records. [response] and
 * [session_limits] configure low-level agents; [agent]/[runtime]/[review]
 * configure Smith runtimes. A host may select a smaller supported schema.
 * client.provider is host policy: select that provider's preset and supply
 * its auth objects before apply_client. Empty base_url/api_key_env/
 * metadata_provider inherit that preset's values. Callbacks must not
 * mutate/close the receiver during load/write_template. */
int cai_config_apply_client(const cai_config *self, cai_client_config *out,
                            cai_error *error);
int cai_config_apply_agent(const cai_config *self, cai_agent_config *out,
                           cai_error *error);
int cai_config_apply_runtime(const cai_config *self,
                             cai_agent_runtime_config *out, cai_error *error);
int cai_config_apply_terminal(const cai_config *self,
                              cai_terminal_tool_config *out, cai_error *error);
/** Destroy configuration and all owned values. NULL is accepted. */
void cai_config_close(cai_config *self);

#ifdef __cplusplus
}
#endif
#endif
