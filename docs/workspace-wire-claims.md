# Workspace startup requirements

Clients can request a specific owner and a compatible subset of startup
settings. The handshake can reject an incompatible attachment while the
existing owner continues to serve its workspace. This matters when a caller
requests settings that a running owner cannot change on attachment.

Core transport carries named requirements. The application assigns meaning
to its own requirements and settings. See `cai/workspace_claims.h` and
[Workspace ownership](workspace-server.md).
