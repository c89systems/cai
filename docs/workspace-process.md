# Workspace process handoff

The executable discovers a compatible workspace owner and can launch one when
needed. The owner restores application state before the frontend attaches.
Automatically launched terminal or batch invocations submit startup work
through the ordinary input path after attachment.

Native embedding starts owners through the application APIs in the host
process. Explicit server mode can retain an owner independently of
the frontend that launched it. [Workspace ownership](workspace-server.md) ·
[Application server](application-server.md)
