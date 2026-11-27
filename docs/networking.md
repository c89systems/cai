# Network prompts and events

CAI can accept a UTF-8 prompt over a frontend TCP listener and publish
workspace events through backend UDP multicast. Both are opt-in.
The prompt listener carries text into the frontend's input path. Its bound
address appears in the applicable frontend status or log.

```sh
cai --prompt-listener 1911
printf 'Summarize the failing tests
' | cai --feed-tcp 1911
```

Workspace events describe activity and can be consumed independently of the
terminal. The generated configuration lists addresses and network settings.
Use a listener scope appropriate to who may submit prompts. [Networking ownership](network-prompt-events.md)
