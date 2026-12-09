# 0010: Server and client worlds in Play

- **Status:** Done
- **Module:** new `engine/replication`, with changes to `engine/script` and `editor/play.cpp`
- **Pull request:** the one that adds this note. The code follows in later PRs.

## What and why

Play runs one copy of the place today, and Scripts and LocalScripts share
one VM. Remotes need two sides that cannot read each other's memory
(plan, "Server and client worlds"). Play will start one server world and
one client world, like Studio's Start Server and Player with one player
(the maintainer, 2026-12-09). The behaviour follows the Creator Hub's
"Client-server runtime" and "Replication" pages.

## How it fits

- **Uses:** `engine/core` (instances, ids, change signals) and `engine/codec`
  (property values and remote arguments as `Packed` values).
- **Used by:** `engine/script` (remotes, which side a script runs on) and
  the editor's Play.
- **Public interface:** `replicator.hpp` (`Replicator`) and `bus.hpp`
  (`RemoteBus`).

## How it works

- **Two worlds.** Play clones the edit place into the server world, as it
  does now. The client world starts as a second clone of the server world
  that leaves out ServerStorage and ServerScriptService. Every copy keeps
  its server twin's `InstanceId`, so ids name the same object on both
  sides. The client clone gets the ids in one pass after cloning, because
  `clone` gives new ids.
- **Replication (server to client only).** The `Replicator` watches the
  server world's replicated containers (everything except ServerStorage
  and ServerScriptService): ChildAdded, ChildRemoved, Changed and
  AttributeChanged. It queues each change as a message keyed by
  `InstanceId`. Once per frame, after server scripts and physics, it
  applies the queue to the client world. A new instance arrives as a
  clone of its subtree with the ids copied. Changes made on the client
  never go back, as in the reference engine. They stay local until the
  server changes the same property again.
- **Physics** runs on the server world only. The client sees parts move
  through replicated CFrames. Network ownership and client-side
  prediction of the player's character come later, with the default
  character.
- **Scripts.** Each world gets its own `ScriptRunner` and `ScriptVM`.
  `should_run` gains a side: the server runs Scripts with RunContext
  Legacy or Server, and the client runs LocalScripts and RunContext Client.
  This matches the docs' table. DataStoreService works only on the
  server. The client's `game:GetService("DataStoreService")` calls fail
  with an error, as in the reference engine.
- **Players.** The player joins the server world first. The `Player` and
  its PlayerGui and Backpack copies replicate to the client, where
  `Players.LocalPlayer` points at the copy. On the server, LocalPlayer is
  nil.
- **Remotes.** `RemoteBus` holds two queues, server to client and client
  to server. Firing packs the arguments with `PackRules::Remote` and
  queues them. Instances travel as `InstanceId` and resolve on the other
  side, or to nil when that side has no twin (probe 07). The bus delivers
  each queue once per frame, so a fired event never arrives in the same
  frame. RemoteFunction uses the same bus, with a reply id and a timeout.
- **Frame order:** server scripts, then physics, then server-to-client
  replication and remote delivery, then client scripts, then client-to-
  server remote delivery.
- **The editor shows the client.** The viewport, Explorer and Properties
  show the client world while playing, as Studio does in Play. A "Server
  / Client" switch in the Play controls changes the view. The command bar
  runs on the side being viewed.
- **Stop** drops the client world, then the server world, then the bus.

## Choices made

- **Both worlds in one process, linked only through queues.** This is
  simpler than sockets and is the plan's loopback design. Nothing but the
  replicator and the bus touches both worlds.
- **Ids instead of pointers to match twins.** Ids already exist, survive
  cloning with one fix-up pass, and work in a future network transport.
- **Whole subtree clones for new instances.** One message per new subtree
  is simpler than a message per property, and a new instance's
  properties change all at once anyway.
- **No client-to-server replication.** The reference engine has none
  apart from character physics, and that comes later.
- **No streaming (StreamingEnabled).** The client gets the whole
  replicated tree. Streaming can come later if large places need it.

## How it is tested

- A replicator test without scripts: changes on the server (a property,
  an attribute, a new part, a removed part, a reparent) show on the client
  after one flush and not before, a client change stays local, and
  ServerStorage never appears.
- Script tests: a LocalScript runs only on the client and a Script only
  on the server. A RemoteEvent round trip arrives on the next frame. An
  instance argument resolves to its twin, or to nil for a server-only
  instance. DataStoreService fails on the client.
- `editor_headless`: Play shows the client world, and Stop returns the
  edit place unchanged.

## Open questions

- Built after this note: remote events that arrive before anything is
  connected wait for the first handler (at most 256 per event, our
  number), as the reference engine queues them. UnreliableRemoteEvent
  behaves like RemoteEvent for now: the 1000-byte limit from probe 07 is
  not enforced yet.
- RemoteFunction (built after this note): an Invoke goes out as a message
  with a call number and the caller yields; the other side runs the
  callback in a new thread and sends a Reply with its results or error.
  Invokes that arrive before the callback is set wait for it. InvokeClient
  fails after 30 seconds (our number). Unverified or simplified: a
  callback's error is also written to that side's Output; a callback
  thread does not stop with the script that set the callback; a callback
  stays stored after its remote is destroyed until Stop.

- The exact frame order between Heartbeat, Stepped and replication. The
  docs give the order of RunService events but not where replication
  falls. The order above is our choice.
- Whether the client's own changes to a replicated property are
  overwritten only when the server changes that property, or on every
  flush. We choose the first, from the docs' wording.
- Network ownership and client physics for the character, with the
  default character task.
