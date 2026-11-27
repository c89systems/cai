# Application socket client

`libcai_app_client` attaches to an existing workspace owner. It exposes typed
operations for role and takeover, input and queues, status, replay, execution
events, prompt recall and catalogs. Frontend state and rendering belong to
the host. [Workspace architecture](workspace-server.md)

Include `cai/app_client.h` and drive `prepare` and `pump` from the frontend's
event loop. The header describes callback lifetimes and operation results.

For a standalone build, set `CAI_BUILD_APP_CLIENT=ON` and turn off
`CAI_BUILD_APP` and `CAI_BUILD_CLI`.
Install the `cai-app-client` component with the core SDK. Its CMake package is
`cai_app_client`, and its pkg-config module is `cai-app-client`.
[Application server](application-server.md)
