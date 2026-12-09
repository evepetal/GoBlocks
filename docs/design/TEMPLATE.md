# NNNN: Title in plain words

- **Status:** Proposed (then Accepted, Done, or Replaced by NNNN)
- **Module:** the folder this lives in, such as `engine/render`
- **Pull request:** link, once there is one

## What and why

Two or three sentences: what this adds and which user-visible behaviour
needs it. Link the Roblox Creator Hub page it follows, if any.

## How it fits

- **Uses:** the modules and libraries it includes (these become its
  `uses` and `libraries` lines in `modules.txt`).
- **Used by:** the modules that will include it.
- **Public interface:** the headers other modules may include, and the
  main types and functions in them. Everything else stays private.

## How it works

The idea in a few paragraphs or a short list, written so that someone who
has not seen the code could find their way around it. Name the files.
Mention threads, ownership (who frees what) and anything that runs every
frame.

## Choices made

Each real alternative you turned down, in one line, and why.

## How it is tested

Which tests check it, including any contract test that pins down what
other modules rely on.

## Open questions

Anything not settled yet. Empty when the status is Done.
