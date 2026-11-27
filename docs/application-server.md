# Application workspace server SDK

`libcai_app_server` runs a workspace owner without a terminal frontend.
It owns configuration, runtime and storage, accepted input, commands and
goals. Use it when the host controls the backend lifecycle and provides
its own interface. [Workspace architecture](workspace-server.md)

Include `cai/app_server.h`. Open and start the owner with per-instance
configuration. Observe readiness before clients attach, then use the owner
API for status and supervisory controls. Explicit STOP and join settle the
lifecycle. The public header defines callback and ownership rules.

For a standalone build, set `CAI_BUILD_APP_SERVER=ON` and turn off
`CAI_BUILD_APP` and `CAI_BUILD_CLI`.
Install the `cai-app-server` component with the core SDK. Its CMake package is
`cai_app_server`, and its pkg-config module is `cai-app-server`.
[Embedding](embedding.md) · [Application client](application-client.md)
