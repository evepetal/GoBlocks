# Prebuilt dependencies

GoBlocks pins six third-party libraries: SDL3, Luau, Jolt, Manifold, LZ4
and Zstandard (the `cmake/*.cmake` files say which versions and why). A
fresh build spends about half its time fetching and compiling them. A
*bundle* is those libraries compiled once, with their headers and licences,
packed into one `.tar.gz` and kept on the
[`deps` release](https://github.com/evepetal/GoBlocks/releases/tag/deps).

You don't have to do anything to use one. When CMake configures a build,
`cmake/PrebuiltDeps.cmake` asks `tools/deps.py find` for a bundle that
matches the build, downloads it with the GitHub CLI (`gh`) if needed, and
uses it. If there is no match, or no `gh`, the libraries are built from
source exactly as before. The configure output says which happened:

    -- Using prebuilt dependencies: ~/.cache/goblocks/deps/deps-ubuntu24.04-gnu13.3.0-debug-…
    -- No prebuilt dependencies for this build (deps-…); building them from source.

To always build from source, configure with `-DGOBLOCKS_PREBUILT_DEPS=OFF`.

## When a bundle matches

Its name, the *key*, is made from everything that changes the compiled
libraries:

- the operating system (`ubuntu24.04`, `arch`, …), because C++ libraries
  built against one system's standard library can fail on another;
- the C and C++ compiler and version;
- the build type (`Debug`, `Release`, or none) and `CMAKE_C_FLAGS` /
  `CMAKE_CXX_FLAGS`, so a sanitizer build gets sanitizer-built libraries;
- a hash of the files that build them: this folder's `CMakeLists.txt`,
  `cmake/PrebuiltDeps.cmake` and each library's `cmake/*.cmake` file.

So changing a pinned version, a library switch or the compiler flags makes
a new key, old bundles simply stop matching, and the build compiles the
libraries itself until someone publishes a bundle for the new key. CI does
that on pushes to `main` (the "Publish prebuilt dependencies" job): for its
own build every time it is missing, and, when the dependency files or the
Ubuntu image changed, for Ubuntu 24.04 cloud containers too, built inside an Ubuntu container by
`build-ubuntu-bundles.sh` (the plain build and CI's sanitizer build).

## What is in a bundle

On the release, each `<key>.tar.gz` has a `<key>.tar.gz.sha256` beside it
(the `sha256sum` format). A download that does not match it is not used.
Inside the archive:

    bundle.txt        what it is and the settings it was built with
    lib/              libSDL3.a, libLuau.*.a, libJolt.a, libmanifold.a,
                      libgoblocks_lz4.a, libgoblocks_zstd.a
    include/<name>/   the headers each library's users need
    flags.cmake       the compile definitions Jolt and Manifold require of
                      code that includes their headers
    share/licenses/goblocks/third-party/   the licence files

`cmake/PrebuiltDeps.cmake` turns these into the same target names the
source build defines (`SDL3::SDL3-static`, `Luau.VM`, `Jolt`, …), so
nothing else in the build knows the difference.

## Making a bundle

Configure a build folder the way you build, then:

    python3 tools/deps.py build build            # build it into ~/.cache/goblocks/deps
    python3 tools/deps.py build build --upload   # and add it to the release
    python3 tools/deps.py list                   # what the release has

Uploading needs `gh` signed in with permission to create releases. Claude
Code cloud sessions do not have that permission, which is why CI uploads.

By hand, without the script, a bundle is just:

    cmake -S deps -B /tmp/deps-build -G Ninja -DCMAKE_INSTALL_PREFIX=/tmp/bundle \
        -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_FLAGS="…same flags as your build…"
    cmake --build /tmp/deps-build
    cmake --install /tmp/deps-build
    tar -C /tmp/bundle -czf <key>.tar.gz .

where `<key>` is the name shown by the "No prebuilt dependencies" line.
Unpack it into `~/.cache/goblocks/deps/<key>/` and add a `bundle.txt` to use
it locally, or attach it to the `deps` release to share it.
