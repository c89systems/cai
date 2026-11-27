# Dynamic tools

Tool packages declare a name, input schema and executor. An agent can load
process packages and, when configured, embedded Lua packages. The package
definition controls the tool contract. The executor handles calls and uses
the runtime's configured execution policy.

Process tools exchange arguments, results and diagnostics through streams.
Lua tools run through the optional Lua executor and get a host-provided
invocation context. Enable and reload only packages you trust with the active
execution mode. [Tool policy](tools.md#tool-policy)

See `cai/plugins.h` and `cai/lua_tools.h` for the package and executor APIs.
The repository includes C and Lua plugin examples. [Examples](https://github.com/c89systems/cai/blob/trunk/examples/README.md)
