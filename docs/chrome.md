# Chrome integration

CAI can use the ChatGPT extension's Chrome connection through a local native
messaging host. The extension and host must both be configured and running.
Use `cai --help` for Chrome setup, status and stop operations. Installed
browser and extension compatibility affects the connection.

The runtime's Chrome capability can work with tabs exposed by the
connection. Only enable it for an agent you trust with that browser.
The CAI browser frontend connects to a CAI workspace and has a separate
lifecycle. [Tools](tools.md) · [Terminal and browser](terminal.md)
