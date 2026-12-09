# engine/replication: server and client worlds

Play runs a server world and a client world. This module makes the
client world and keeps it in step with the server: every server change
reaches the client once per frame, and nothing goes back. Design:
`docs/design/0010-server-and-client-worlds.md`.

| File | What it holds |
| --- | --- |
| `replicator.hpp/.cpp` | `Replicator`: the client copy, the id index of both worlds, and `flush()`. Start here. |
| `remote_bus.hpp/.cpp` | `RemoteBus`: the two loopback queues RemoteEvent calls wait in until the frame's delivery point, with instances swapped for their twins in the receiving world. |

## Rules

- Its interface is `replicator.hpp` (the `public` line in `modules.txt`).
- Uses `engine/core`, and `engine/codec` for remote arguments.
- The two worlds are matched by `InstanceId`: a client copy keeps its
  server twin's id. `client_twin` and `server_twin` look one up from the
  other.
- ServerStorage and ServerScriptService never reach the client. A
  reference to something the client lacks reads as nil there.
- Changes wait in lists until `flush()`. New subtrees, moves and removals
  go first, in the order they happened, then property and attribute
  values.
- One thread only, the engine's main loop.
- Tests: `tests/test_replication.cpp`. The script side of remotes is
  `engine/script/remotes.hpp`.
