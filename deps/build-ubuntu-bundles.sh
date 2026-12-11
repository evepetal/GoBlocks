#!/usr/bin/env bash
# Builds the Ubuntu 24.04 bundles that cloud containers use, inside an
# Ubuntu container, and adds them to the "deps" release. CI builds the same
# bundles directly on its Ubuntu 24.04 runner; this script is for building them
# by hand. Anyone with podman and
# write access can run it by hand from the repository root:
#
#     GH_TOKEN=$(gh auth token) bash deps/build-ubuntu-bundles.sh
#
# It makes one bundle per build configuration cloud threads commonly use:
# the plain default build, and CI's Debug build with sanitizers.
set -euo pipefail

: "${GH_TOKEN:?set GH_TOKEN to a token that may upload release assets}"
repo="${GH_REPO:-evepetal/GoBlocks}"

# What runs inside the container, as plain shell. The repository is mounted
# read-only at /src; build folders and the bundle cache stay in /tmp.
inside='
set -euo pipefail
bash /src/tools/setup-cloud.sh > /tmp/setup.log
apt-get install -y -q --no-install-recommends gh git ca-certificates > /dev/null
ci_flags="-fsanitize=address,undefined,float-cast-overflow"
cmake -S /src -B /tmp/plain -G Ninja -DGOBLOCKS_BUILD_TESTS=OFF > /dev/null
python3 /src/tools/deps.py build /tmp/plain --upload --if-missing
cmake -S /src -B /tmp/ci -G Ninja -DGOBLOCKS_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_CXX_FLAGS="$ci_flags" -DCMAKE_EXE_LINKER_FLAGS="$ci_flags" > /dev/null
python3 /src/tools/deps.py build /tmp/ci --upload --if-missing
'

podman run --rm --pull=newer \
    -v "$PWD:/src:ro" -e GH_TOKEN -e GH_REPO="$repo" \
    docker.io/library/ubuntu:24.04 bash -c "$inside"
