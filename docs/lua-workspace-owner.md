# Lua workspace owner

The Lua owner facade starts and supervises the same workspace backend as
the C server SDK. It accepts per-instance settings and exposes status and
control. Use it when a Lua host owns the runtime lifecycle. Attach a
frontend after the owner is ready. Stop and join the owner before disposal.
[Application server](application-server.md) · [Lua](lua.md)
