#!/usr/bin/env python3
"""Check and use the module rules in modules.txt.

Usage (run from anywhere; paths are relative to the repository):

    python3 tools/modules.py check
        Read every C++ file in a listed module and fail if an #include
        breaks a rule in modules.txt. Prints one line per broken rule, with
        the file, the line number and what to do about it.

    python3 tools/modules.py affected [--base REV]
        Print a CTest regular expression for the tests that a change can
        NOT break, for `ctest -E` (exclude). The change is
        `git diff REV HEAD` (REV defaults to HEAD^1, which on a pull
        request's merge commit is the target branch). Prints nothing when
        every test should run. Skipping, rather than picking, means a test
        that no module lists in modules.txt always runs.

Why this exists: the rules about which module may use which used to live
only in prose. Prose drifts. This script keeps the rules true, and it is
plain enough that a person can read it end to end and know exactly what CI
checks. It has no dependencies beyond the Python standard library.
"""

import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RULES_FILE = os.path.join(ROOT, "modules.txt")
CPP_EXTENSIONS = (".hpp", ".h", ".cpp", ".cc", ".inl")
# Folders that may hold C++ code without being a module: tests may include
# anything (they test every module), and these hold no GoBlocks code.
NOT_MODULES = ("tests", "build", "packaging", "assets", "api", "tools", "cmake", "docs")


CONTRACTS = "tests/contracts"


def test_file(test):
    """The source file of a CTest test: tests/test_<name>.cpp, or
    tests/contracts/test_<name>.cpp for a contract test. None if it has no
    file of its own (it runs the goblocks executable)."""
    for folder in ("tests", CONTRACTS):
        path = f"{folder}/test_{test}.cpp"
        if os.path.isfile(os.path.join(ROOT, path)):
            return path
    return None


class Module:
    def __init__(self, folder):
        self.folder = folder
        self.about = ""
        self.uses = []
        self.libraries = []
        self.public = None  # None means every header is public
        self.tests = []


def read_rules():
    """Parse modules.txt into (modules by folder, library header prefixes)."""
    modules = {}
    libraries = {}
    current = None
    with open(RULES_FILE, encoding="utf-8") as f:
        for number, line in enumerate(f, start=1):
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            word, _, rest = line.partition(" ")
            values = rest.split()
            if word == "library":
                libraries[values[0]] = values[1:]
            elif word == "module":
                current = Module(values[0])
                modules[current.folder] = current
            elif current is None:
                sys.exit(f"modules.txt:{number}: '{word}' must come after a 'module' line")
            elif word == "about":
                current.about = rest.strip()
            elif word == "uses":
                current.uses += values
            elif word == "libraries":
                current.libraries += values
            elif word == "public":
                current.public = (current.public or []) + values
            elif word == "tests":
                current.tests += values
            else:
                sys.exit(f"modules.txt:{number}: unknown word '{word}'")

    # Catch typos in the rules themselves before trusting them.
    for module in modules.values():
        for used in module.uses:
            if used not in modules:
                sys.exit(f"modules.txt: {module.folder} uses '{used}', which has no module block")
        for library in module.libraries:
            if library not in libraries:
                sys.exit(f"modules.txt: {module.folder} lists library '{library}', which has no library line")
    return modules, libraries


def module_of(path, modules):
    """The module a repository-relative path belongs to, or None.

    The longest matching folder wins, so a future engine/core/x module
    would take its files away from engine/core."""
    best = None
    for folder in modules:
        if path == folder or path.startswith(folder + "/"):
            if best is None or len(folder) > len(best):
                best = folder
    return best


def library_of(header, libraries):
    for name, prefixes in libraries.items():
        for prefix in prefixes:
            if header == prefix or header.startswith(prefix):
                return name
    return None


INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]')


def resolve_quoted(including_file, header):
    """Where a #include "..." points, as a repository-relative path.

    Tried in the same order the compiler tries: next to the including file,
    then from the repository root (the include path every target gets).
    Returns None for headers outside the source tree, such as the generated
    reflection tables in the build folder."""
    beside = os.path.normpath(os.path.join(os.path.dirname(including_file), header))
    if os.path.isfile(os.path.join(ROOT, beside)):
        return beside.replace(os.sep, "/")
    if os.path.isfile(os.path.join(ROOT, header)):
        return os.path.normpath(header).replace(os.sep, "/")
    return None


def cpp_files_under(folder):
    for directory, subfolders, files in os.walk(os.path.join(ROOT, folder)):
        subfolders.sort()
        for name in sorted(files):
            if name.endswith(CPP_EXTENSIONS):
                yield os.path.relpath(os.path.join(directory, name), ROOT).replace(os.sep, "/")


def unlisted_code_folders(modules):
    """Top-level folders, and folders under engine/, that hold C++ code but
    have no module block. A new module must be added to modules.txt."""
    candidates = []
    for name in sorted(os.listdir(ROOT)):
        if os.path.isdir(os.path.join(ROOT, name)) and not name.startswith(".") and name not in NOT_MODULES:
            candidates.append(name)
    engine = os.path.join(ROOT, "engine")
    if os.path.isdir(engine):
        candidates = [c for c in candidates if c != "engine"]
        candidates += ["engine/" + n for n in sorted(os.listdir(engine)) if os.path.isdir(os.path.join(engine, n))]
    problems = []
    for folder in candidates:
        if module_of(folder, modules) is None and any(True for _ in cpp_files_under(folder)):
            problems.append(f"{folder}: holds C++ code but has no block in modules.txt. "
                            f"Add one (with about, uses and tests) and a {folder}/README.md.")
    return problems


def check_file(path, owner, uses, allowed_libraries, modules, libraries, problems, see_private=(), own_public=None):
    """Check every #include in one file.

    owner is the module the file belongs to (its own includes are always
    fine), uses the modules it may include, allowed_libraries the
    third-party libraries it may include, see_private the modules whose
    private headers it may include anyway (a module's own unit tests),
    own_public the owner's public headers when path is one of them."""
    with open(os.path.join(ROOT, path), encoding="utf-8", errors="replace") as f:
        for number, line in enumerate(f, start=1):
            match = INCLUDE.match(line)
            if not match:
                continue
            bracket, header = match.groups()
            where = f"{path}:{number}"
            if bracket == "<":
                if os.path.isfile(os.path.join(ROOT, header)):
                    # The repository root is on the include path, so
                    # <engine/...> reaches GoBlocks code too; check it like
                    # a quoted include.
                    target = os.path.normpath(header).replace(os.sep, "/")
                else:
                    library = library_of(header, libraries)
                    if library and library not in allowed_libraries:
                        problems.append(f"{where}: {owner} may not use the library '{library}' "
                                        f"(<{header}>). Allowed: {', '.join(allowed_libraries) or 'none'}.")
                    continue
            else:
                target = resolve_quoted(path, header)
                if target is None:
                    continue  # generated or third-party header, not GoBlocks source
            other = module_of(target, modules)
            if other is not None and other == owner and own_public is not None:
                # A public header that includes a private one makes that
                # one part of the interface too, so every user of the
                # module would rebuild when it changes.
                name = target[len(other) + 1:]
                if name not in own_public:
                    problems.append(f"{where}: public header includes {target}, which is private to {owner}. "
                                    f"Add it to the module's 'public' line, or move what is needed into the .cpp file.")
                continue
            if other is None or other == owner:
                continue
            if other not in uses:
                problems.append(f"{where}: {owner} may not include {target} from {other}. "
                                f"Allowed: {', '.join(uses) or 'nothing'}. If this dependency "
                                f"is right, add it to the 'uses' line in modules.txt and say why in the PR.")
            elif modules[other].public is not None and other not in see_private:
                name = target[len(other) + 1:]
                if name not in modules[other].public:
                    problems.append(f"{where}: {target} is private to {other}. "
                                    f"Include one of its public headers instead: {', '.join(modules[other].public)}.")


def check():
    modules, libraries = read_rules()
    problems = unlisted_code_folders(modules)
    warnings = []  # printed, but do not fail the check
    checked = 0
    for module in modules.values():
        if not os.path.isdir(os.path.join(ROOT, module.folder)):
            continue  # listed ahead of time; its code has not landed yet
        if not os.path.isfile(os.path.join(ROOT, module.folder, "README.md")):
            problems.append(f"{module.folder}: has no README.md saying what the module does and how to change it.")
        for path in cpp_files_under(module.folder):
            if module_of(path, modules) != module.folder:
                continue  # belongs to a more specific module, checked there
            checked += 1
            is_public = module.public is not None and path[len(module.folder) + 1:] in module.public
            check_file(path, module.folder, module.uses, module.libraries, modules, libraries, problems,
                       own_public=module.public if is_public else None)

    # A test listed under a module is skipped when that module is untouched,
    # so it must not reach code outside what the module itself can reach.
    # Otherwise a change there could break the test without running it.
    owners = {}
    for module in modules.values():
        for test in module.tests:
            owners.setdefault(test, []).append(module)
    for test, listed_under in sorted(owners.items()):
        path = test_file(test)
        if path is None:
            continue  # runs the app, or has not landed yet
        reach = set()
        allowed_libraries = set()
        for module in listed_under:
            reach.add(module.folder)
            reach.update(module.uses)
            allowed_libraries.update(module.libraries)
        checked += 1
        # A module's own unit tests may look inside it; a contract test
        # checks what other modules can rely on, so public headers only.
        is_contract = path.startswith(CONTRACTS + "/")
        check_file(path, f"test '{test}' (listed under {', '.join(m.folder for m in listed_under)})",
                   sorted(reach), sorted(allowed_libraries), modules, libraries, problems,
                   see_private=[] if is_contract else [m.folder for m in listed_under])

    # Every contract test must be listed under the modules it checks, or a
    # change to them would skip it.
    if os.path.isdir(os.path.join(ROOT, CONTRACTS)):
        for name in sorted(os.listdir(os.path.join(ROOT, CONTRACTS))):
            if name.startswith("test_") and name.endswith(".cpp"):
                test = name[len("test_"):-len(".cpp")]
                if test not in owners:
                    problems.append(f"{CONTRACTS}/{name}: list '{test}' on the 'tests' line of every "
                                    f"module it checks in modules.txt.")

    for line in warnings + problems:
        print(line)
    print(f"modules.py: checked {checked} files in {len(modules)} modules, "
          f"{len(problems)} problem{'s' if len(problems) != 1 else ''}.", file=sys.stderr)
    return 1 if problems else 0


def affected(base):
    modules, _ = read_rules()
    changed = subprocess.run(["git", "diff", "--name-only", base, "HEAD"], cwd=ROOT,
                             check=True, capture_output=True, text=True).stdout.split()

    # A change outside every module (the root CMakeLists, cmake/, api/,
    # tools/, CI) or to the shared test helpers can affect anything.
    touched = set()
    for path in changed:
        if path.startswith("tests/"):
            continue  # a test file change is picked up through the test name below
        if path.startswith("docs/") or path.endswith(".md"):
            continue  # documentation cannot break a test
        if path == "modules.txt":
            continue  # only read by this script and the check above
        module = module_of(path, modules)
        if module is None:
            return ""  # run everything
        touched.add(module)

    # Every module that uses a touched module, directly or through another,
    # can break too, so walk the 'uses' lines backwards until nothing new.
    grew = True
    while grew:
        grew = False
        for module in modules.values():
            if module.folder not in touched and any(used in touched for used in module.uses):
                touched.add(module.folder)
                grew = True

    # Skip the tests of modules the change cannot reach, unless the test's
    # own file changed (tests/test_<name>.cpp).
    changed_tests = set()
    for path in changed:
        name = os.path.basename(path)
        if path.startswith("tests/") and name.startswith("test_") and name.endswith(".cpp"):
            changed_tests.add(name[len("test_"):-len(".cpp")])
        elif path.startswith("tests/"):
            return ""  # a shared helper or test data: run everything
    skip = set()
    for module in modules.values():
        if module.folder not in touched:
            skip.update(t for t in module.tests if t not in changed_tests)
    # Never skip a test that a touched module also lists.
    for folder in touched:
        skip.difference_update(modules[folder].tests)
    if not skip:
        return ""
    return "^(" + "|".join(sorted(skip)) + ")$"


def main():
    if len(sys.argv) >= 2 and sys.argv[1] == "check":
        sys.exit(check())
    if len(sys.argv) >= 2 and sys.argv[1] == "affected":
        base = "HEAD^1"
        if len(sys.argv) == 4 and sys.argv[2] == "--base":
            base = sys.argv[3]
        print(affected(base))
        return
    print(__doc__)
    sys.exit(2)


if __name__ == "__main__":
    main()
