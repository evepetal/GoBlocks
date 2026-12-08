# GoBlocks

An offline 3D game engine and editor for building worlds from parts,
scripted in Luau. Early development: this repo currently holds the engine's
class and property database and the C++ property system built from it.

## Install

Download `GoBlocks.flatpak` from the
[latest release](https://github.com/evepetal/GoBlocks/releases) (or the
`nightly` pre-release for the newest build from `main`), then:

    flatpak install --user GoBlocks.flatpak
    flatpak run io.github.evepetal.GoBlocks --version

## Layout

    api/classes.gbapi     classes, properties, types, defaults, categories
    api/enums.gbapi       enums ("verify" = check numbers before binary files)
    api/globals.gbapi     script globals, libraries and data types
    api/excluded.gbapi    online-only classes and members that are left out
    tools/gen_api.py      checks the database and writes the C++ tables
    engine/core/          Value, Reflection, Instance
    app/                  the goblocks executable
    tests/                tests run by CTest
    assets/icons/         editor icon map and vendored Lucide icons
    packaging/            desktop file, icon, metainfo, Flatpak manifest

## Build from source

Needs CMake 3.24+, a C++20 compiler, Ninja and Python 3.

    cmake -S . -B build -G Ninja
    cmake --build build
    ctest --test-dir build --output-on-failure
    ./build/goblocks --class Part

Build the Flatpak locally:

    flatpak-builder --user --install --force-clean build-flatpak \
        packaging/flatpak/io.github.evepetal.GoBlocks.yml

## Editor icons

Editor icons come from [Lucide](https://lucide.dev/icons/). To add or change
one, edit `assets/icons/icons.map`, then run
`python3 tools/fetch_icons.py <lucide checkout>`; CTest checks every mapped
icon is vendored.

## Adding a property

Add one line under the right class and `@Category` in `api/classes.gbapi`,
then rebuild. The generator stops the build with a list of problems if the
line is wrong or names something on the exclusion list.

## Licence

Copyright (c) 2026 evepetal. All rights reserved. See `LICENSE`.
Third-party components keep their own licences; see `THIRD_PARTY_NOTICES.md`.
