# Application maintenance utilities

The application receiver handles help, version, configuration dumps, login,
agent publication, session listing and deletion, import/export and other
maintenance without running inference or starting a workspace owner. It
opens the resources needed by the requested operation.

Utilities resolve paths and environment for each invocation. The host
retains ownership of its process state and any supplied logger. Session
exports read saved state directly. [Embedding](embedding.md) ·
[Configuration](configuration.md) · [Native export](workspace-export.md)
