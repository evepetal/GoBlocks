# app: the goblocks executable

`main.cpp` reads the command line. With no arguments it opens the editor;
flags such as `--self-test` run a job without a window and exit. Keep this
file short: real work belongs in a module, and `main.cpp` only picks which
module to call.

- Tests: the `self_test` CTest test runs `goblocks --self-test`.
