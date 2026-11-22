#ifndef CAI_CLI_WEB_H
#define CAI_CLI_WEB_H

/** Run in the headless executable's web child, before creating any threads.
 * Takes the control socket, receives the owner identity, then serves until
 * the headless owner closes that socket. */
int cai_cli_web_run(int control, const char *runtime, const char *workspace,
                    unsigned short port, long replay_turns);

#endif
