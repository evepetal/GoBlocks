#!/usr/bin/env python3
"""Prebuilt dependency bundles: build the pinned libraries once, reuse them.

A fresh build spends about half its time compiling the same pinned
libraries (SDL3, Luau, Jolt, Manifold, LZ4, Zstandard). A bundle is those
libraries already compiled, with their headers and licences, packed into
one .tar.gz. Bundles are kept as assets of the "deps" release on GitHub, so
any machine with the GitHub CLI (gh) can download one instead of compiling.

A bundle is only used when it was built exactly the way this build would
build the libraries itself: same operating system, same compilers, same
build type and compiler flags, and the same dependency files in cmake/.
All of that goes into the bundle's name (its "key"), so a bundle that does
not match is simply never found and CMake builds from source as before.

Commands:

    python3 tools/deps.py find --build-type ... (CMake runs this)
        Prints the key, then on a second line the folder of the matching
        bundle, downloading it first if needed. No second line: no bundle.

    python3 tools/deps.py build BUILD_DIR [--upload] [--if-missing]
        Builds the bundle that matches an existing, configured build
        folder (it reads BUILD_DIR/CMakeCache.txt) and, with --upload,
        adds it to the "deps" release. --if-missing skips all of that when
        the release already has it. Then reconfigure BUILD_DIR to use it.

    python3 tools/deps.py list
        Lists the files on the "deps" release. Each bundle has a .sha256
        file beside it; a download that does not match it is not used.

Everything this script does can be done by hand: deps/README.md shows the
plain cmake, tar and gh commands.
"""

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
RELEASE_TAG = "deps"

# The files that decide how the libraries are built. Changing any of them
# changes every key, so old bundles stop matching and new ones get built.
RECIPE_FILES = [
    "deps/CMakeLists.txt",
    "cmake/SDL.cmake",
    "cmake/Luau.cmake",
    "cmake/Jolt.cmake",
    "cmake/Manifold.cmake",
    "cmake/FormatDependencies.cmake",
    "cmake/PrebuiltDeps.cmake",
]


def cache_root():
    """Where unpacked bundles live: ~/.cache/goblocks/deps by default."""
    base = os.environ.get("XDG_CACHE_HOME") or Path.home() / ".cache"
    return Path(base) / "goblocks" / "deps"


def os_name():
    """'ubuntu24.04', 'arch', 'fedora41'… from /etc/os-release."""
    fields = {}
    try:
        for line in Path("/etc/os-release").read_text().splitlines():
            if "=" in line:
                name, value = line.split("=", 1)
                fields[name] = value.strip().strip('"')
    except OSError:
        return platform.system().lower()
    return fields.get("ID", "linux") + fields.get("VERSION_ID", "")


def short(text):
    """Lower-case letters, digits and dots only, for use in a file name."""
    return re.sub(r"[^a-z0-9.]+", "", text.lower())


def bundle_key(c_compiler, cxx_compiler, build_type, c_flags, cxx_flags):
    """The bundle's name without .tar.gz. Readable parts first, then a hash.

    Example: deps-ubuntu24.04-gnu13.3.0-debug-3f2a9c0d1e7b
    """
    recipe = hashlib.sha256()
    for name in RECIPE_FILES:
        recipe.update(name.encode() + b"\0")
        recipe.update((REPO_ROOT / name).read_bytes() + b"\0")
    for value in (c_compiler, cxx_compiler, build_type, c_flags, cxx_flags):
        recipe.update(value.strip().encode() + b"\0")
    readable = [os_name(), short(cxx_compiler), short(build_type) or "nobuildtype"]
    return "deps-" + "-".join(readable) + "-" + recipe.hexdigest()[:12]


def gh_available():
    return shutil.which("gh") is not None


def gh_api(*args, **kwargs):
    """Runs `gh api` (GitHub's REST API, which works wherever gh does)."""
    kwargs.setdefault("text", True)
    return subprocess.run(["gh", "api", *args], capture_output=True, **kwargs)


def release():
    """The "deps" release as a dict, or None if it does not exist yet."""
    result = gh_api("repos/" + repo_name() + "/releases/tags/" + RELEASE_TAG, text=True)
    return json.loads(result.stdout) if result.returncode == 0 else None


def download(key, quiet):
    """Download and unpack one bundle from the release. True on success."""
    if not gh_available():
        if not quiet:
            print("deps.py: gh (the GitHub CLI) is not installed", file=sys.stderr)
        return False
    assets = {asset["name"]: asset["id"] for asset in (release() or {}).get("assets", [])}
    name = key + ".tar.gz"
    if name not in assets or name + ".sha256" not in assets:
        return False
    with tempfile.TemporaryDirectory() as temp:
        archive = Path(temp) / name
        checksum = Path(temp) / (name + ".sha256")
        for asset, path in ((name, archive), (name + ".sha256", checksum)):
            with path.open("wb") as out:
                result = subprocess.run(
                    ["gh", "api", "-H", "Accept: application/octet-stream",
                     "repos/" + repo_name() + "/releases/assets/" + str(assets[asset])],
                    stdout=out, timeout=600)
            if result.returncode != 0:
                return False
        # The .sha256 file is uploaded with the bundle (see upload()). A
        # damaged or swapped archive does not match it and is not used.
        expected = checksum.read_text().split()[0]
        if sha256_of(archive) != expected:
            print("deps.py: " + name + " does not match its .sha256 file; not using it",
                  file=sys.stderr)
            return False
        unpack(archive, cache_root() / key)
    return True


def sha256_of(path):
    digest = hashlib.sha256()
    with open(path, "rb") as file:
        for block in iter(lambda: file.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def unpack(archive, target):
    """Unpack into a temporary folder first, so a half-unpacked bundle is
    never mistaken for a whole one."""
    target.parent.mkdir(parents=True, exist_ok=True)
    partial = target.with_name(target.name + ".partial")
    shutil.rmtree(partial, ignore_errors=True)
    with tarfile.open(archive) as tar:
        tar.extractall(partial, filter="data")
    shutil.rmtree(target, ignore_errors=True)
    partial.rename(target)


def repo_name():
    """owner/name of the GitHub repository: $GH_REPO, else the origin remote."""
    if os.environ.get("GH_REPO"):
        return os.environ["GH_REPO"]
    url = subprocess.run(["git", "-C", str(REPO_ROOT), "remote", "get-url", "origin"],
                         capture_output=True, text=True).stdout.strip()
    match = re.search(r"github\.com[:/]+([^/]+/[^/]+?)(\.git)?/?$", url)
    if match:
        return match.group(1)
    match = re.search(r"/git/([^/]+/[^/]+?)(\.git)?/?$", url)  # proxied clones
    return match.group(1) if match else "evepetal/GoBlocks"


def command_find(args):
    key = bundle_key(args.c_compiler, args.cxx_compiler, args.build_type,
                     args.c_flags, args.cxx_flags)
    print(key)
    folder = cache_root() / key
    if (folder / "bundle.txt").exists() or download(key, quiet=True):
        print(folder)
    return 0


def read_cache(build_dir):
    """The settings of a configured build folder, from CMakeCache.txt."""
    values = {}
    for line in (Path(build_dir) / "CMakeCache.txt").read_text().splitlines():
        match = re.match(r"^([A-Za-z_0-9]+):[A-Z]+=(.*)$", line)
        if match:
            values[match.group(1)] = match.group(2)
    return values


def command_build(args):
    # Configure the build folder again first, so the key in its cache
    # matches the dependency files as they are now.
    subprocess.run(["cmake", args.build_dir], check=True, stdout=subprocess.DEVNULL)
    cache = read_cache(args.build_dir)
    settings = {
        "CMAKE_C_COMPILER": cache["CMAKE_C_COMPILER"],
        "CMAKE_CXX_COMPILER": cache["CMAKE_CXX_COMPILER"],
        "CMAKE_BUILD_TYPE": cache.get("CMAKE_BUILD_TYPE", ""),
        "CMAKE_C_FLAGS": cache.get("CMAKE_C_FLAGS", ""),
        "CMAKE_CXX_FLAGS": cache.get("CMAKE_CXX_FLAGS", ""),
    }
    key = cache.get("GOBLOCKS_DEPS_KEY")
    if not key:
        sys.exit("deps.py: configure the build folder with cmake first "
                 "(GOBLOCKS_DEPS_KEY is not in its CMakeCache.txt)")

    if args.if_missing and key + ".tar.gz" in released_bundles():
        print("deps.py: " + key + " is already on the release")
        return 0

    work = cache_root() / (key + ".work")
    prefix = work / key
    shutil.rmtree(work, ignore_errors=True)
    configure = ["cmake", "-S", str(REPO_ROOT / "deps"), "-B", str(work / "build"),
                 "-G", "Ninja", "-DCMAKE_INSTALL_PREFIX=" + str(prefix)]
    configure += ["-D" + name + "=" + value for name, value in settings.items()]
    for command in (configure,
                    ["cmake", "--build", str(work / "build")],
                    ["cmake", "--install", str(work / "build")]):
        print("+ " + " ".join(command), flush=True)
        subprocess.run(command, check=True)

    # What this bundle is, in words, for anyone who opens it.
    lines = ["GoBlocks prebuilt dependencies", "key: " + key, "os: " + os_name()]
    lines += [name + ": " + value for name, value in settings.items()]
    (prefix / "bundle.txt").write_text("\n".join(lines) + "\n")

    archive = work / (key + ".tar.gz")
    with tarfile.open(archive, "w:gz") as tar:
        tar.add(prefix, arcname=".")
    unpack(archive, cache_root() / key)
    print("deps.py: built " + str(archive))

    try:
        if args.upload:
            upload(archive)
    except subprocess.CalledProcessError as error:
        print("deps.py: upload failed: " + str(error.stderr or "").strip()
              + "\nThe bundle is still in " + str(cache_root() / key)
              + " for this machine.", file=sys.stderr)
        return 1
    finally:
        shutil.rmtree(work)
    return 0


def upload(archive):
    """Adds a bundle and its .sha256 file (same format as sha256sum) to the release."""
    checksum = archive.with_name(archive.name + ".sha256")
    checksum.write_text(sha256_of(archive) + "  " + archive.name + "\n")
    upload_file(archive)
    upload_file(checksum)


def upload_file(path):
    """Adds one file to the release, replacing a file of the same name."""
    archive = Path(path)
    repo = repo_name()
    info = release()
    if info is None:
        result = gh_api("repos/" + repo + "/releases", "-f", "tag_name=" + RELEASE_TAG,
                        "-f", "name=Prebuilt dependencies", "-F", "prerelease=true",
                        "-f", "body=Compiled third-party libraries for faster builds. "
                        "Made by tools/deps.py; see deps/README.md.", text=True, check=True)
        info = json.loads(result.stdout)
    for asset in info.get("assets", []):  # replace an older copy
        if asset["name"] == archive.name:
            gh_api("-X", "DELETE", "repos/" + repo + "/releases/assets/" + str(asset["id"]), check=True)
    gh_api("-X", "POST", "-H", "Content-Type: application/octet-stream", "--input", str(archive),
           "https://uploads.github.com/repos/" + repo + "/releases/" + str(info["id"])
           + "/assets?name=" + archive.name, check=True)
    print("deps.py: uploaded " + archive.name + " to the " + RELEASE_TAG + " release")


def released_bundles():
    """File names of the bundles on the release (empty if there is none)."""
    return [asset["name"] for asset in (release() or {}).get("assets", [])]


def recipe_hash():
    """A hash of the dependency files alone (no compiler or flags)."""
    recipe = hashlib.sha256()
    for name in RECIPE_FILES:
        recipe.update((REPO_ROOT / name).read_bytes())
    return recipe.hexdigest()[:12]


def command_recipe_hash(args):
    print(recipe_hash())
    return 0


def command_upload(args):
    upload_file(args.file)
    return 0


def command_list(args):
    for name in released_bundles():
        print(name)
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)

    find = commands.add_parser("find", help="print the folder of a matching bundle")
    for name in ("c-compiler", "cxx-compiler", "build-type", "c-flags", "cxx-flags"):
        find.add_argument("--" + name, default="")
    find.set_defaults(run=command_find)

    build = commands.add_parser("build", help="build the bundle for a build folder")
    build.add_argument("build_dir")
    build.add_argument("--upload", action="store_true", help="add it to the release")
    build.add_argument("--if-missing", action="store_true",
                       help="do nothing if the release already has this bundle")
    build.set_defaults(run=command_build)

    commands.add_parser("list", help="list bundles on the release").set_defaults(run=command_list)
    commands.add_parser("recipe-hash", help="hash of the dependency files (CI uses it)"
                        ).set_defaults(run=command_recipe_hash)
    upload_one = commands.add_parser("upload", help="add one file to the release (CI uses it)")
    upload_one.add_argument("file")
    upload_one.set_defaults(run=command_upload)

    args = parser.parse_args()
    return args.run(args)


if __name__ == "__main__":
    sys.exit(main())
