# 0019: The wider script services

- **Status:** Accepted
- **Module:** `engine/script`, with instance tags in `engine/core`
- **Pull request:** the CollectionService pull request (first step)

## What and why

The plan's row "CollectionService, TweenService, RunService, HttpService
JSON, StudioService, InsertService from local files" is six services. They
share no code, so each lands as its own pull request in this order:
RunService (done, PR 103), CollectionService, TweenService, HttpService's
JSON and GUID methods, StudioService, then InsertService from local
files. Behaviour follows each service's page on the Creator Hub.

## How it fits

- **Uses:** `engine/core` only, plus `engine/formats` for importing
  Roblox tags. TweenService will use the scheduler's frame step.
- **Used by:** scripts and plugins.
- **Public interface:** new `Instance` members in `engine/core/instance.hpp`
  (tags and descendant signals). Every service binding stays private to
  `engine/script`.

## How it works (CollectionService)

- Tags live in a hidden, script-unreadable `Tags` string property on
  Instance, one tag per line (`engine/core/tags.cpp`). Being a property,
  they are saved, cloned and undone with no extra code. Roblox files keep
  tags as a Base64 blob separated by zero bytes; the importer splits it.
- `set_parent` fires `descendant_added()` and `descendant_removing()` on
  every ancestor for the moved instance and each of its descendants. The
  subtree is only walked when some ancestor has a listener.
- A change to `Tags` fires `tag_changed_below(who, tag, added)` on the
  instance and each ancestor.
- `collection_service.cpp` connects once to the place root's three
  signals and fires the per-tag signals that scripts asked for.
  `GetTagged` and `GetAllTags` walk the place each call.

## Choices made

- A dedicated tag list on Instance with its own file encoding: turned down,
  as it needs new code in both native formats, Clone and undo.
- A newline separator instead of the zero byte: native XML cannot hold a
  zero byte. A tag with a line break is refused (our rule; the reference
  engine's limits on tag names are unverified).
- DescendantRemoving fires after the move, not before it as the reference
  engine does: firing before would let a handler move the instance while
  `set_parent` is half done.
- TagAdded and TagRemoved (the service's own events) are left out for now.
