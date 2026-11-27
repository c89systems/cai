# Prompt recall over workspace sockets

Prompt recall is an editor view of previous user input and saved drafts.
The owner supplies recall in a bounded history window. Recall is stored
separately from the displayed transcript and model continuation.

The client API provides history retrieval and draft saving. The frontend owns
the current draft and decides how to present recalled text. [Sessions](sessions.md) ·
[Terminal attachment](terminal-attachment.md)
