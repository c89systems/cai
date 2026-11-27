# Shared kanban

Kanban stores shared boards and tasks in the configured application store.
A session can select a board and work with it through the application
commands or registered tools. Use `/todo help` for current operations.

C and Lua hosts can embed board access independently of the terminal.
HTTP routing and caller authorization belong to the integrating host.
See the public kanban receivers in `cai/app.h` and `cai/tools/todo.h`.
[Embedding](embedding.md) · [Shared context](context.md)
