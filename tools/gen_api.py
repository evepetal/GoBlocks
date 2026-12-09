#!/usr/bin/env python3
"""GoBlocks API generator.

Reads api/classes.gbapi, api/enums.gbapi, api/globals.gbapi and api/excluded.gbapi, checks them,
and writes:
  <out>/api.json            the full class database, for tools and tests
  <out>/reflection.gen.hpp  C++ tables used by the engine's reflection

Exit code 1 (with every problem listed) if the database is inconsistent.

Usage: python3 tools/gen_api.py [repo_root] [out_dir]   (out_dir defaults to api/generated)
"""
from __future__ import annotations

import json
import re
import sys
from dataclasses import dataclass, field
from pathlib import Path

SCALAR_TYPES = {
    "bool", "int", "float", "double", "string", "Source", "Content",
    "Color3", "BrickColor", "Vector2", "Vector3", "CFrame", "UDim", "UDim2",
    "Rect", "Faces", "PhysicalProperties", "NumberRange", "NumberSequence",
    "ColorSequence",
}
FLAGS = {"ro", "hidden", "nosave", "noscript"}
CLASS_TAGS = {"abstract", "service", "nocreate"}
# How many comma-separated numbers each composite default needs.
# A sequence default is one constant value (a number, or a colour in 0..255).
ARITY = {"Color3": 3, "Vector2": 2, "Vector3": 3, "UDim": 2, "UDim2": 4, "Rect": 4,
         "NumberRange": 2, "NumberSequence": 1, "ColorSequence": 3}

CPP_TYPE = {
    "bool": "Bool", "int": "Int", "float": "Float", "double": "Double",
    "string": "String", "Source": "Source", "Content": "Content",
    "Color3": "Color3", "BrickColor": "BrickColor", "Vector2": "Vector2",
    "Vector3": "Vector3", "CFrame": "CFrame", "UDim": "UDim", "UDim2": "UDim2",
    "Rect": "Rect", "Faces": "Faces", "PhysicalProperties": "PhysicalProperties",
    "NumberRange": "NumberRange", "NumberSequence": "NumberSequence",
    "ColorSequence": "ColorSequence",
}


@dataclass
class Prop:
    name: str
    type: str
    default: str | None
    flags: set[str]
    category: str
    line: int


@dataclass
class Klass:
    name: str
    parent: str | None
    tags: set[str]
    line: int
    props: list[Prop] = field(default_factory=list)


@dataclass
class Enum:
    name: str
    verify: bool
    items: dict[str, int] = field(default_factory=dict)


def strip(line: str) -> str:
    return line.split("#", 1)[0].rstrip() if not line.lstrip().startswith("#") else ""


def parse_enums(path: Path, errors: list[str]) -> dict[str, Enum]:
    enums: dict[str, Enum] = {}
    cur: Enum | None = None
    for n, raw in enumerate(path.read_text().splitlines(), 1):
        line = strip(raw)
        if not line.strip():
            continue
        m = re.fullmatch(r"enum (\w+)( verify)?", line)
        if m:
            if m[1] in enums:
                errors.append(f"enums:{n}: enum {m[1]} declared twice")
            cur = enums[m[1]] = Enum(m[1], bool(m[2]))
            continue
        m = re.fullmatch(r"\s+(\w+) = (-?\d+)", line)
        if m and cur:
            if m[1] in cur.items:
                errors.append(f"enums:{n}: {cur.name}.{m[1]} declared twice")
            if int(m[2]) in cur.items.values():
                errors.append(f"enums:{n}: {cur.name} value {m[2]} used twice")
            cur.items[m[1]] = int(m[2])
            continue
        errors.append(f"enums:{n}: cannot parse: {raw.strip()}")
    return enums


def parse_classes(path: Path, errors: list[str]) -> dict[str, Klass]:
    classes: dict[str, Klass] = {}
    cur: Klass | None = None
    category = "Data"
    prop_re = re.compile(
        r"\s+(\w+) (\w+(?:<\w+>)?|Enum\.\w+)"
        r"(?: = (\"[^\"]*\"|[^!]+?))?((?: ![a-z]+)*)"
    )
    for n, raw in enumerate(path.read_text().splitlines(), 1):
        line = strip(raw)
        if not line.strip():
            continue
        m = re.fullmatch(r"class (\w+)(?: : (\w+))?((?: \w+)*)", line)
        if m:
            tags = set(m[3].split())
            bad = tags - CLASS_TAGS
            if bad:
                errors.append(f"classes:{n}: unknown class tag {sorted(bad)}")
            if m[1] in classes:
                errors.append(f"classes:{n}: class {m[1]} declared twice")
            cur = classes[m[1]] = Klass(m[1], m[2], tags, n)
            category = "Data"
            continue
        m = re.fullmatch(r"\s+@(\w+)", line)
        if m and cur:
            category = m[1]
            continue
        # `  Active = true` inside a subclass: same property, new default.
        m = re.fullmatch(r"\s+(\w+) = (\"[^\"]*\"|\S.*)", line)
        if m and cur:
            cur.props.append(Prop(m[1], "", m[2].strip(), {"override"}, category, n))
            continue
        m = prop_re.fullmatch(line)
        if m and cur:
            flags = {f for f in m[4].split("!") if f.strip()}
            flags = {f.strip() for f in flags}
            bad = flags - FLAGS
            if bad:
                errors.append(f"classes:{n}: unknown flag {sorted(bad)}")
            default = m[3].strip() if m[3] else None
            cur.props.append(Prop(m[1], m[2], default, flags, category, n))
            continue
        errors.append(f"classes:{n}: cannot parse: {raw.strip()}")
    return classes


def parse_excluded(path: Path, errors: list[str]) -> tuple[set[str], set[str]]:
    ex_classes: set[str] = set()
    ex_members: set[str] = set()
    for n, raw in enumerate(path.read_text().splitlines(), 1):
        line = strip(raw).strip()
        if not line:
            continue
        m = re.fullmatch(r"class (\w+)", line)
        if m:
            ex_classes.add(m[1])
            continue
        m = re.fullmatch(r"member (\w+)\.(\w+)", line)
        if m:
            ex_members.add(f"{m[1]}.{m[2]}")
            continue
        errors.append(f"excluded:{n}: cannot parse: {raw.strip()}")
    return ex_classes, ex_members


GLOBAL_TYPE_FOR = {  # property type -> the data type scripts construct it with
    "Color3": "Color3", "BrickColor": "BrickColor", "Vector2": "Vector2",
    "Vector3": "Vector3", "CFrame": "CFrame", "UDim": "UDim", "UDim2": "UDim2",
    "Rect": "Rect", "Faces": "Faces", "PhysicalProperties": "PhysicalProperties",
    "Content": "Content", "NumberRange": "NumberRange",
    "NumberSequence": "NumberSequence", "ColorSequence": "ColorSequence",
}


def parse_globals(path: Path, errors: list[str]) -> dict:
    g = {"globals": {}, "libraries": {}, "datatypes": [], "excluded": {}}
    seen: dict[str, int] = {}

    def claim(name: str, n: int) -> None:
        if name in seen:
            errors.append(f"globals:{n}: {name} already declared on line {seen[name]}")
        seen[name] = n

    for n, raw in enumerate(path.read_text().splitlines(), 1):
        line = strip(raw).strip()
        if not line:
            continue
        m = re.fullmatch(r"global (\w+) (function|value) (luau|engine)", line)
        if m:
            claim(m[1], n)
            g["globals"][m[1]] = {"kind": m[2], "source": m[3]}
            continue
        m = re.fullmatch(r"library (\w+) (luau|engine): ([\w ]+)", line)
        if m:
            claim(m[1], n)
            members = m[3].split()
            dup = {x for x in members if members.count(x) > 1}
            if dup:
                errors.append(f"globals:{n}: library {m[1]} lists {sorted(dup)} twice")
            g["libraries"][m[1]] = {"source": m[2], "members": members}
            continue
        m = re.fullmatch(r"datatype (\w+)", line)
        if m:
            claim(m[1], n)
            g["datatypes"].append(m[1])
            continue
        m = re.fullmatch(r"excluded (global|datatype) (\w+): (.+)", line)
        if m:
            claim(m[2], n)
            g["excluded"][m[2]] = {"kind": m[1], "reason": m[3]}
            continue
        errors.append(f"globals:{n}: cannot parse: {raw.strip()}")
    return g


def validate_globals(g: dict, classes: dict[str, Klass]) -> list[str]:
    errors: list[str] = []
    for need in ("game", "workspace", "script", "Enum", "print", "require", "typeof"):
        if need not in g["globals"]:
            errors.append(f"globals: required global {need} is missing")
    for need in ("task", "math", "string", "table"):
        if need not in g["libraries"]:
            errors.append(f"globals: required library {need} is missing")
    used = {GLOBAL_TYPE_FOR[p.type] for c in classes.values() for p in c.props
            if p.type in GLOBAL_TYPE_FOR}
    for t in sorted(used | {"Instance"}):
        if t not in g["datatypes"]:
            errors.append(f"globals: properties use {t} but no datatype {t} is declared")
    for name in g["datatypes"]:
        if name in classes and name != "Instance":
            errors.append(f"globals: datatype {name} clashes with a class name")
    return errors


def ancestors(classes: dict[str, Klass], name: str) -> list[str]:
    chain, seen = [], set()
    while name and name in classes and name not in seen:
        seen.add(name)
        chain.append(name)
        name = classes[name].parent
    return chain


def check_default(p: Prop, where: str, classes, enums, errors: list[str]) -> None:
    d, t = p.default, p.type
    if d is None:
        if "ro" not in p.flags and "nosave" not in p.flags:
            errors.append(f"{where}: saved, writable property has no default")
        return
    if d == "nil":
        if not (t.startswith("Ref<") or t == "PhysicalProperties"):
            errors.append(f"{where}: nil default only allowed for Ref and PhysicalProperties")
        return
    if t.startswith("Enum."):
        e = enums.get(t[5:])
        if not e:
            errors.append(f"{where}: unknown enum {t}")
        elif d not in e.items:
            errors.append(f"{where}: {d} is not an item of {t}")
        return
    if t.startswith("Ref<"):
        errors.append(f"{where}: Ref default must be nil")
        return
    if t in ("string", "Source", "Content"):
        if not re.fullmatch(r'"[^"]*"', d):
            errors.append(f"{where}: string default must be quoted")
        return
    if t == "bool":
        if d not in ("true", "false"):
            errors.append(f"{where}: bool default must be true or false")
        return
    if t in ("int", "BrickColor"):
        if not re.fullmatch(r"-?\d+", d):
            errors.append(f"{where}: {t} default must be an integer")
        return
    if t in ("float", "double"):
        if not re.fullmatch(r"-?(\d+(\.\d+)?|inf)", d):  # inf: no limit (MaxDistance)
            errors.append(f"{where}: {t} default must be a number")
        return
    if t == "CFrame":
        if d != "identity":
            errors.append(f"{where}: CFrame default must be identity")
        return
    if t in ARITY:
        parts = d.split(",")
        # "inf" is allowed for limits with no bound (UISizeConstraint.MaxSize);
        # strtof in engine/core/reflection.cpp reads it.
        if len(parts) != ARITY[t] or not all(re.fullmatch(r"-?(\d+(\.\d+)?|inf)", x) for x in parts):
            errors.append(f"{where}: {t} default needs {ARITY[t]} numbers")
        elif t in ("Color3", "ColorSequence") and not all(0 <= float(x) <= 255 for x in parts):
            errors.append(f"{where}: {t} components must be 0..255")
        return
    errors.append(f"{where}: type {t} cannot have a default here")


def resolve_overrides(classes: dict[str, Klass], errors: list[str]) -> None:
    """An override line gives an inherited property a new default for this
    class and its subclasses. It becomes a copy of the inherited property
    carrying the new default, flagged "override"; the reflection database
    replaces the inherited entry with it (engine/core/reflection.cpp)."""
    for c in classes.values():
        for i, p in enumerate(c.props):
            if p.type or "override" not in p.flags:
                continue
            base = next((q for a in ancestors(classes, c.name)[1:] for q in classes[a].props
                         if q.name == p.name and "override" not in q.flags), None)
            if base is None:
                errors.append(f"classes:{p.line}: {c.name}.{p.name} overrides a property no parent has")
                continue
            c.props[i] = Prop(p.name, base.type, p.default, (base.flags - {"override"}) | {"override"},
                              base.category, p.line)


def validate(classes, enums, ex_classes, ex_members) -> list[str]:
    errors: list[str] = []
    if "Instance" not in classes or classes["Instance"].parent:
        errors.append("Instance must exist and be the root class")
    resolve_overrides(classes, errors)
    for c in classes.values():
        if c.parent and c.parent not in classes:
            errors.append(f"classes:{c.line}: {c.name} extends unknown class {c.parent}")
        chain = ancestors(classes, c.name)
        if chain[-1] != "Instance":
            errors.append(f"classes:{c.line}: {c.name} does not descend from Instance (cycle or gap)")
        if c.name in ex_classes:
            errors.append(f"classes:{c.line}: {c.name} is on the offline exclusion list")
        if "service" in c.tags and "nocreate" not in c.tags:
            errors.append(f"classes:{c.line}: service {c.name} must also be nocreate")
        inherited = {}
        for a in chain[1:]:
            for p in classes[a].props:
                inherited.setdefault(p.name, a)
        own = set()
        for p in c.props:
            where = f"classes:{p.line}: {c.name}.{p.name}"
            if p.name in own:
                errors.append(f"{where}: declared twice in the class")
            own.add(p.name)
            if p.name in inherited and "override" not in p.flags:
                errors.append(f"{where}: already inherited from {inherited[p.name]}")
            if f"{c.name}.{p.name}" in ex_members:
                errors.append(f"{where}: is on the offline exclusion list")
            base = p.type
            if base.startswith("Ref<"):
                target = base[4:-1]
                if target not in classes:
                    errors.append(f"{where}: Ref to unknown class {target}")
            elif base.startswith("Enum."):
                if base[5:] not in enums:
                    errors.append(f"{where}: unknown enum {base}")
            elif base not in SCALAR_TYPES:
                errors.append(f"{where}: unknown type {base}")
            check_default(p, where, classes, enums, errors)
    for m in ex_members:
        cls = m.split(".")[0]
        if cls not in classes and cls not in ex_classes and cls not in {
            "HttpService", "InsertService", "ContentProvider",
        }:
            errors.append(f"excluded: member {m} names a class that is not declared")
    return errors


def cpp_str(s: str) -> str:
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def emit_cpp(classes: dict[str, Klass], enums: dict[str, Enum],
             ex_classes: set[str] | None = None, g: dict | None = None) -> str:
    order = sorted(classes, key=lambda n: (len(ancestors(classes, n)), n))
    index = {n: i for i, n in enumerate(order)}
    out = [
        "// Generated by tools/gen_api.py from api/*.gbapi. Do not edit.",
        "#pragma once",
        "// Only engine/core/reflection.cpp includes this file; the types it",
        "// fills in are written by hand in engine/core/api_types.hpp.",
        '#include "engine/core/api_types.hpp"',
        "",
        "namespace goblocks::api {",
        "",
    ]
    for e in enums.values():
        items = ", ".join(f"{{{cpp_str(k)}, {v}}}" for k, v in e.items.items())
        out.append(f"inline constexpr EnumItemInfo kEnum_{e.name}[] = {{{items}}};")
    out.append("inline constexpr EnumInfo kEnums[] = {")
    for e in enums.values():
        out.append(f"    {{{cpp_str(e.name)}, kEnum_{e.name}, {len(e.items)}}},")
    out += ["};", ""]
    for n in order:
        c = classes[n]
        if not c.props:
            continue
        out.append(f"inline constexpr PropInfo kProps_{n}[] = {{")
        for p in c.props:
            if p.type.startswith("Ref<"):
                vt, arg = "Ref", p.type[4:-1]
            elif p.type.startswith("Enum."):
                vt, arg = "Enum", p.type[5:]
            else:
                vt, arg = CPP_TYPE[p.type], ""
            flags = "|".join(
                f for f, k in (("ReadOnly", "ro"), ("Hidden", "hidden"),
                               ("NoSave", "nosave"), ("NoScript", "noscript"),
                               ("Override", "override"))
                if k in p.flags
            ) or "0"
            dflt = cpp_str(p.default) if p.default is not None else "nullptr"
            out.append(
                f"    {{{cpp_str(p.name)}, ValueType::{vt}, {cpp_str(arg)}, "
                f"{dflt}, {cpp_str(p.category)}, {flags}}},"
            )
        out.append("};")
    out.append("")
    out.append("inline constexpr ClassInfo kClasses[] = {")
    for n in order:
        c = classes[n]
        parent = index[c.parent] if c.parent else -1
        flags = "|".join(
            f for f, k in (("Abstract", "abstract"), ("Service", "service"), ("NoCreate", "nocreate"))
            if k in c.tags
        ) or "0"
        props = f"kProps_{n}" if c.props else "nullptr"
        out.append(f"    {{{cpp_str(n)}, {parent}, {flags}, {props}, {len(c.props)}}},")
    out += ["};", ""]
    ex = sorted(ex_classes or ())
    out.append("// Classes left out because they reach outside services.")
    out.append("inline constexpr const char* kExcludedClasses[] = {")
    out += [f"    {cpp_str(n)}," for n in ex]
    out += ["};", ""]
    g = g or {"globals": {}, "libraries": {}, "datatypes": [], "excluded": {}}
    out += [
        "// Every name in a script's global scope.",
        "inline constexpr GlobalInfo kGlobals[] = {",
    ]
    for name, info in g["globals"].items():
        kind = "Function" if info["kind"] == "function" else "Value"
        eng = "true" if info["source"] == "engine" else "false"
        out.append(f"    {{{cpp_str(name)}, GlobalKind::{kind}, {eng}}},")
    for name, info in g["libraries"].items():
        eng = "true" if info["source"] == "engine" else "false"
        out.append(f"    {{{cpp_str(name)}, GlobalKind::Library, {eng}}},")
    for name in g["datatypes"]:
        out.append(f"    {{{cpp_str(name)}, GlobalKind::DataType, true}},")
    out += ["};", "", "inline constexpr LibraryMemberInfo kLibraryMembers[] = {"]
    for name, info in g["libraries"].items():
        eng = "true" if info["source"] == "engine" else "false"
        for m in info["members"]:
            out.append(f"    {{{cpp_str(name)}, {cpp_str(m)}, {eng}}},")
    out += ["};", "", "// Globals left out on purpose, with the reason shown to scripts.",
            "inline constexpr ExcludedGlobalInfo kExcludedGlobals[] = {"]
    for name, info in g["excluded"].items():
        out.append(f"    {{{cpp_str(name)}, {cpp_str(info['reason'])}}},")
    out += ["};", "", "}  // namespace goblocks::api", ""]
    return "\n".join(out)


def check_value_types(header: Path) -> list[str]:
    """The ValueType enum is written by hand in api_types.hpp so readers can
    see it; make sure it lists exactly the types this script emits, in the
    same order (the order is the enum's numbering)."""
    match = re.search(r"enum class ValueType[^{]*\{(.*?)\};", header.read_text(), re.S)
    if not match:
        return [f"{header}: no 'enum class ValueType' found"]
    body = re.sub(r"//[^\n]*", "", match.group(1))
    declared = [name.strip() for name in body.split(",") if name.strip()]
    expected = sorted(set(CPP_TYPE.values())) + ["Ref", "Enum"]
    if declared != expected:
        return [f"{header}: ValueType must be exactly {', '.join(expected)} "
                f"(in that order), but it is {', '.join(declared)}"]
    return []


def main() -> int:
    root = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent)
    api = root / "api"
    errors: list[str] = []
    enums = parse_enums(api / "enums.gbapi", errors)
    classes = parse_classes(api / "classes.gbapi", errors)
    ex_classes, ex_members = parse_excluded(api / "excluded.gbapi", errors)
    errors += validate(classes, enums, ex_classes, ex_members)
    globs = parse_globals(api / "globals.gbapi", errors)
    errors += validate_globals(globs, classes)
    errors += check_value_types(root / "engine" / "core" / "api_types.hpp")
    if errors:
        print(f"{len(errors)} problem(s) in the API database:", file=sys.stderr)
        for e in errors:
            print("  " + e, file=sys.stderr)
        return 1

    gen = Path(sys.argv[2]) if len(sys.argv) > 2 else api / "generated"
    gen.mkdir(parents=True, exist_ok=True)
    data = {
        "enums": {e.name: {"verify": e.verify, "items": e.items} for e in enums.values()},
        "classes": {
            c.name: {
                "parent": c.parent,
                "tags": sorted(c.tags),
                "properties": [
                    {"name": p.name, "type": p.type, "default": p.default,
                     "flags": sorted(p.flags), "category": p.category}
                    for p in c.props
                ],
            }
            for c in classes.values()
        },
        "excluded": {"classes": sorted(ex_classes), "members": sorted(ex_members)},
        "script_environment": globs,
    }
    (gen / "api.json").write_text(json.dumps(data, indent=2) + "\n")
    (gen / "reflection.gen.hpp").write_text(emit_cpp(classes, enums, ex_classes, globs))
    n_props = sum(len(c.props) for c in classes.values())
    print(f"OK: {len(classes)} classes, {n_props} properties, {len(enums)} enums, "
          f"{len(ex_classes)} excluded classes, {len(ex_members)} excluded members; "
          f"{len(globs['globals'])} globals, {len(globs['libraries'])} libraries "
          f"({sum(len(l['members']) for l in globs['libraries'].values())} members), "
          f"{len(globs['datatypes'])} data types, {len(globs['excluded'])} excluded globals")
    return 0


if __name__ == "__main__":
    sys.exit(main())
