# GoBlocks

GoBlocks is a 3D game engine and editor written in C++ from scratch. You
build places out of parts and models in the editor, shape them with block
modelling, script them in Luau, and extend the editor with plugins. It runs
offline and has no accounts, marketplace or cloud services.

GoBlocks is in early development. What works today:

- **Editor:** a window with a 3D viewport, Explorer, Properties and Output
  panels, a ribbon, Move, Scale and Rotate tools, and undo and redo.
- **Block modelling:** parts in several shapes, and Union, Intersect, Negate
  and Separate to combine them into solids.
- **Play:** press Play to run Scripts, LocalScripts and ModuleScripts in
  Luau, with physics on unanchored parts, and Stop to return to the edit
  state.
- **Characters:** original Blocky (rigid) and Jointed (bending at joints)
  rig presets.
- **Renderer:** Vulkan drawing with sun shadows, culling, and detail levels
  for far-away unions.
- **Plugins:** plugins can add toolbars and tools and react to the mouse
  and keyboard in the viewport.
- **Frame profiler:** named zones, a frame-time graph and a timeline.
- **Files:** `.gbp` (place) and `.gbm` (model) in a compact binary form, and
  `.gbpx` and `.gbmx` in XML. Other place and model formats can be opened
  and converted but are not saved back.
- **Command line:** `goblocks --check` and `--convert` work on files without
  the editor.

The class, property and enum database lives in plain text in `api/*.gbapi`;
`tools/gen_api.py` checks it and turns it into C++ tables.

## Install the Flatpak

Every push to `main` replaces the build on the
[nightly release](https://github.com/evepetal/GoBlocks/releases/tag/nightly).
Tags such as `v0.1.0` get their own release on the
[releases page](https://github.com/evepetal/GoBlocks/releases).

The app runs on the `org.freedesktop.Platform` 25.08 runtime, which Flatpak
fetches from Flathub. If you have not added Flathub before:

    flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo

Download and install the nightly build:

    curl -LO https://github.com/evepetal/GoBlocks/releases/download/nightly/GoBlocks.flatpak
    flatpak install --user GoBlocks.flatpak

Check that it works:

    flatpak run io.github.evepetal.GoBlocks --version

To move to a newer nightly, download the file again and add `--reinstall` to
the install command. To remove GoBlocks:

    flatpak uninstall --user io.github.evepetal.GoBlocks

Run with no arguments to open the editor, or give a file to open it. The
command-line options are:

    goblocks --version        print the version
    goblocks --classes        list every class
    goblocks --class Part     show a class's properties and their defaults
    goblocks --globals        list script globals and libraries
    goblocks --self-test      create one of every creatable class
    goblocks --check FILE     open a file and report what it holds
    goblocks --convert FILE OUTPUT  save a file in another format

Under Flatpak, put `flatpak run io.github.evepetal.GoBlocks` in place of
`goblocks`.

## Build from source

You need CMake 3.28 or newer, a C++20 compiler, Ninja and
Python 3. Ubuntu 24.04 and newer ship it; on older systems such as Ubuntu
22.04 or Debian 12, install a newer CMake with `pip install cmake`.
glslangValidator compiles the shaders; without it the build
fetches and builds its own copy. On Debian or Ubuntu:

    sudo apt install cmake ninja-build g++ python3 glslang-tools

On a fresh Ubuntu or Debian machine or cloud container, one command
installs all of that plus the X11, Wayland and Vulkan packages the editor
window and the GPU tests need (including lavapipe, Mesa's software Vulkan
driver, for machines without a GPU). It is a plain list of apt packages
with a comment on each:

    bash tools/setup-cloud.sh

The render test draws a small scene on the GPU and is skipped when there is
no Vulkan driver. Mesa's software driver (`mesa-vulkan-drivers`) is enough.

Configure, build and run the tests:

    cmake -S . -B build -G Ninja
    cmake --build build
    ctest --test-dir build --output-on-failure

The binary is `build/goblocks`:

    ./build/goblocks --class Part

The build runs `tools/gen_api.py` whenever a file in `api/` changes. If the
database has a mistake, the generator lists every problem it found and the
build stops.

To skip the tests, configure with `-DGOBLOCKS_BUILD_TESTS=OFF`. CI builds a
Debug configuration with AddressSanitizer, UndefinedBehaviorSanitizer and
`-Werror`. To build the same way locally:

    cmake -S . -B build-ci -G Ninja -DCMAKE_BUILD_TYPE=Debug \
        -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -Werror"
    cmake --build build-ci
    ctest --test-dir build-ci --output-on-failure

### Prebuilt dependencies

The pinned libraries (SDL3, Luau, Jolt, Manifold, LZ4, Zstandard) take
about half of a fresh build. If the GitHub CLI (`gh`) is installed and
signed in, CMake downloads them already compiled from the `deps` release
when a bundle matches your system, compiler and flags, and otherwise
builds them from source as usual. `deps/README.md` explains how matching
works and how to make a bundle; `-DGOBLOCKS_PREBUILT_DEPS=OFF` turns it off.

### Faster rebuilds (optional)

Three switches make builds faster without changing the program. All are
off by default; `cmake/BuildSpeed.cmake` explains each one and the rare
case where it can break a build:

    cmake -S . -B build -G Ninja -DGOBLOCKS_UNITY_BUILD=ON \
        -DGOBLOCKS_PRECOMPILED_HEADERS=ON -DGOBLOCKS_USE_MOLD=ON

`GOBLOCKS_USE_MOLD` needs the mold linker (`sudo pacman -S mold` on Arch,
`sudo apt install mold` on Debian or Ubuntu).

### Check the module rules

`modules.txt` says which module may include which. Check it by hand with:

    python3 tools/modules.py check

### Checks before each commit

CI first refuses compiled or generated files (`.pyc`, object files, build
folders, the generated API tables; the list is in `tools/check_files.py`)
and then checks the module rules. To run both on your machine before every
commit, turn on the repository's hook once:

    git config core.hooksPath tools/hooks

`tools/hooks/pre-commit` is a three-line shell script; both checks can also
be run by hand (`python3 tools/check_files.py`, `python3 tools/modules.py
check`).

### Build the Flatpak locally

This needs `flatpak-builder`. The manifest builds in Release mode and runs the
tests as part of the build.

    flatpak-builder --user --install --install-deps-from=flathub --force-clean \
        build-flatpak packaging/flatpak/io.github.evepetal.GoBlocks.yml
    flatpak run io.github.evepetal.GoBlocks --version

## Repository layout

[ARCHITECTURE.md](ARCHITECTURE.md) explains how the parts fit together and
where to make common changes.

    api/classes.gbapi     classes, properties, types, defaults, categories
    api/enums.gbapi       enums ("verify" = check numbers before binary files)
    api/globals.gbapi     script globals, libraries and data types
    api/excluded.gbapi    classes and members that GoBlocks leaves out on purpose
    tools/gen_api.py      checks the database and writes the C++ tables
    tools/fetch_icons.py  vendors and checks the Lucide editor icons
    engine/core/          Value, Reflection, Instance
    editor/               the editor window, one file per panel
    cmake/                pinned third-party libraries
    app/                  the goblocks executable
    tests/                tests run by CTest
    assets/icons/         editor icon map and vendored Lucide icons
    packaging/            desktop file, icon, metainfo, Flatpak manifest
    .github/workflows/    CI: build, test, Flatpak, releases

## Adding a property

Add one line under the right class and `@Category` in `api/classes.gbapi`,
then rebuild. The generator rejects the line if it is malformed or names
something on the exclusion list.

## Editor icons

Editor icons come from [Lucide](https://lucide.dev/icons/). To add or change
one, edit `assets/icons/icons.map`, then run
`python3 tools/fetch_icons.py <lucide checkout>`. CTest fails if a mapped icon
is missing from `assets/icons/lucide/`.

## Licence

GoBlocks is open source under the [Apache License 2.0](LICENSE). See
`NOTICE` for the copyright notice. Contributions are accepted under the same
licence (see `CONTRIBUTING.md`).

Third-party components keep their own licences. They are listed in
`THIRD_PARTY_NOTICES.md` and installed with every build.

GoBlocks is not affiliated with or endorsed by Roblox Corporation.
