# Network input and event ownership

The frontend handles TCP prompt receipt and outbound prompt delivery where
supported. The owner handles workspace event publication, reception tools
and endpoint registration. Workspace and attachment identities link live
network metadata to a saved session.

Core network code is available to runtime hosts. The application supplies
the storage and frontend adapters. [Networking](networking.md) ·
[Workspace ownership](workspace-server.md)
