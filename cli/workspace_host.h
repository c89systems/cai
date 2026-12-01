#ifndef CAI_CLI_WORKSPACE_HOST_H
#define CAI_CLI_WORKSPACE_HOST_H
#include "app_internal.h"
#include "form_host.h"
#include "network_host.h"
#include "typing.h"
#include <cai/app_view.h>
#include <cai/workspace_server.h>
#include <poll.h>
#define CAI_CLI_WORKSPACE_HOST_FDS                                             \
  (CAI_WORKSPACE_SERVER_FDS + 2U * CAI_ATTACHMENT_LIMIT + 3U)
typedef struct cai_cli_workspace_host cai_cli_workspace_host;
cai_cli_form_host *cai_cli_workspace_host_forms(cai_cli_workspace_host *);
struct cai_cli_pouch;
/* Owner-thread socket binding, without a terminal or renderer. Its transcript
 * publisher owns one retained context reader worker. Holds endpoint ownership
 * until close, after runtime/store shutdown. */
int cai_cli_workspace_host_open(const char *runtime_directory,
                                const char *workspace, const char *name,
                                const cai_workspace_claim *, size_t claim_count,
                                const cai_attachment_config *lifetime,
                                const cai_input_controller_config *admission,
                                cai_app_bridge *bridge,
                                struct pslog_logger *logger,
                                cai_cli_workspace_host **out, cai_error *error);
int cai_cli_workspace_host_ready(cai_cli_workspace_host *, cai_error *);
int cai_cli_workspace_host_web_port(cai_cli_workspace_host *, unsigned short,
                                    cai_error *);
/** Publish a workspace typing profile to subscribed browser attachments. */
void cai_cli_workspace_host_typing(cai_cli_workspace_host *,
                                   const cai_cli_typing *);
/** Offer one prompt to a ready browser, if one is attached. */
int cai_cli_workspace_host_type(cai_cli_workspace_host *, const char *,
                                int *offered, cai_error *);
/** Check a bound editor with request=0, or privately settle its revert
 * command. NULL text only reports that there is no restored draft. */
int cai_cli_workspace_host_draft(cai_cli_workspace_host *,
                                 unsigned long long producer,
                                 unsigned long long request, const char *text,
                                 cai_error *);
void cai_cli_workspace_host_pty(cai_cli_workspace_host *, cai_environment *,
                                int tui_disabled, int browser_enabled);
void cai_cli_workspace_host_browser_shell(cai_cli_workspace_host *,
                                          int enabled);
/** Append to the bounded workspace Commands view on the owner loop.
 * Text is a display heading. Raw subprocess bytes retain terminal controls. */
void cai_cli_workspace_host_commands(cai_cli_workspace_host *, int text,
                                     const void *, size_t);
/** Register a session with this workspace feed. Returns one on first use,
 * before either replay or live output from the session is appended. */
int cai_cli_workspace_host_commands_session(cai_cli_workspace_host *,
                                            const char *);
void cai_cli_workspace_host_images(cai_cli_workspace_host *, const char *,
                                   size_t);
/** Owner work remains busy through its durable terminal record and settlement.
 * Returns the current lifetime, including a reconnect-cancellable drain. */
int cai_cli_workspace_host_activity(cai_cli_workspace_host *, int busy,
                                    cai_attachment_state *, cai_error *);
int cai_cli_workspace_host_draining(cai_cli_workspace_host *);
/** Borrow a synchronous owner action through close/unbind. Authorization is
 * checked immediately before invocation, never in a later trusted mailbox. */
void cai_cli_workspace_host_cancel(cai_cli_workspace_host *,
                                   int (*)(void *, cai_error *), void *);
/** Select before producer binding, outside the socket decoder callback.
 * NULL selector means a new session. Borrow callback/context to close. */
void cai_cli_workspace_host_selection(cai_cli_workspace_host *,
                                      int (*)(void *, const char *,
                                              const char *, cai_error *),
                                      void *);
void cai_cli_workspace_host_prompt_limit(cai_cli_workspace_host *,
                                         unsigned int);
/** Borrow immutable runtime catalog metadata through context unbind. Publishes
 * one bounded completion row at a time; does no discovery or model work. */
int cai_cli_workspace_host_catalog(cai_cli_workspace_host *,
                                   cai_agent_runtime *, cai_error *);
/** Replace the completion names after the corresponding command lists them. */
int cai_cli_workspace_host_models(cai_cli_workspace_host *,
                                  const cai_model_catalog *, size_t,
                                  cai_error *);
int cai_cli_workspace_host_reasoning(cai_cli_workspace_host *, const char *,
                                     const char *const *, size_t, cai_error *);
/** Invalidate reasoning choices if the requested model changes. */
void cai_cli_workspace_host_reasoning_model(cai_cli_workspace_host *,
                                            const char *);
/* Borrow the owner snapshot only for this call. Cache semantic changes; no
 * socket I/O, subscriber callbacks or elapsed-only publication here. */
int cai_cli_workspace_host_status(cai_cli_workspace_host *,
                                  const cai_app_view *, cai_error *);
/* Bind only after queue restoration; unbind before runtime destruction.
 * Unbind durably releases disconnected editors' holds without draft delivery.
 */
int cai_cli_workspace_host_input(cai_cli_workspace_host *,
                                 cai_input_controller *, const char *session,
                                 cai_error *);
int cai_cli_workspace_host_history(cai_cli_workspace_host *,
                                   struct cai_cli_pouch *, cai_error *);
/** Borrow history client/options through close; own networking in the backend.
 */
int cai_cli_workspace_host_network(cai_cli_workspace_host *, cai_cli_pouch *,
                                   const cai_cli_options *, const char *,
                                   cai_error *);
int cai_cli_workspace_host_network_call(void *, const char *, const char *,
                                        cai_sink *, cai_error *);
void cai_cli_workspace_host_network_stop(cai_cli_workspace_host *);
void cai_cli_workspace_host_network_cancel(cai_cli_workspace_host *);
void cai_cli_workspace_host_network_close(cai_cli_workspace_host *);
/* Append socket interests; shorten timeout for deadlines or credit-ready work.
 * Capacity must cover CAI_CLI_WORKSPACE_HOST_FDS. */
int cai_cli_workspace_host_prepare(cai_cli_workspace_host *, struct pollfd *,
                                   size_t capacity, size_t *count,
                                   long *timeout, cai_error *);
int cai_cli_workspace_host_pump(cai_cli_workspace_host *, int *stopping,
                                cai_error *);
/** Bounded output-only progress from an application document producer. Never
 * dispatch socket input or reenter application commands. Slow subscribers
 * retain the ordinary bounded backlog and native catch-up behavior. */
int cai_cli_workspace_host_progress(cai_cli_workspace_host *, cai_error *);
int cai_cli_workspace_host_terminal(cai_cli_workspace_host *,
                                    const cai_agent_runtime_event *,
                                    cai_error *);
/** Publish bounded backend bang output without journaling raw bytes. */
int cai_cli_workspace_host_shell(cai_cli_workspace_host *, uint64_t sequence,
                                 uint64_t offset, const void *, size_t,
                                 int final, int *accepted, cai_error *);
void cai_cli_workspace_host_admission(cai_cli_workspace_host *,
                                      cai_input_controller_config *);
void cai_cli_workspace_host_stop(cai_cli_workspace_host *);
void cai_cli_workspace_host_close(cai_cli_workspace_host *);
#endif
