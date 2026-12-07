# Session messaging

Messaging lets agents submit text to named queues. The receiving workspace
owns acceptance, approval and delivery. A delivered message enters the same
input lifecycle as other accepted work. [Input queues](workspace-server.md#input-and-command-lifecycle)

Incoming messages normally wait for operator approval and can be edited
before acceptance. Autoqueue is an explicit option. Use `/queue` to inspect
or configure the active queue and `/autoqueue` to control approval behavior.
See the generated configuration for the messaging store, queue name and
acknowledgement settings.

Use [network prompts](networking.md) for a connection into an active frontend
and [shared context](context.md) for searchable data instead of messages.
