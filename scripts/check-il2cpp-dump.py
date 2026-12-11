#!/usr/bin/env python3
"""Check the IL2CPP bindings under src/ against an Il2CppDumper dump.cs.

  check-il2cpp-dump.py check <dump.cs> [--old <dump.cs>]
      Every binding class, member and hook target used in the source must exist in the dump with
      matching static-ness and argument count. With --old, also lists used members whose
      declaration changed between the two dumps.

  check-il2cpp-dump.py diff <old dump.cs> <new dump.cs>
      Full member diff of every class the source binds, to spot drift the bindings do not use yet.

Produce dump.cs with Il2CppDumper (github.com/STFC-Mod/Il2CppDumper) from GameAssembly and
global-metadata.dat of the client you target, and keep the il2cpp.h it writes next to dump.cs:
base classes are resolved from it.
This is a static text match: it does not check C++ types the way the runtime does, so
a clean run is necessary but not sufficient. Members reached only through unbound wrappers
(Widget<T>, List<T>, ...) are not checked.
"""
# Postponed annotations keep the `X | None` hints working on the Python 3.9 that ships with Xcode.
from __future__ import annotations

import argparse
import difflib
import os
import re
from collections import defaultdict
from dataclasses import dataclass, field
from pathlib import Path

SRC_ROOT = Path(__file__).resolve().parent.parent / 'src'

# --- dump.cs ---

TYPE_HEAD = re.compile(
    r'^(?:\[.*\]\s*)?(?:(?:public|private|protected|internal|static|sealed|abstract|readonly|ref|unsafe|partial)\s+)*'
    r'(class|struct|interface|enum)\s+(\S+?)(?:<[^>]*>)?(?:\s*:\s*([^/]+?))?\s*//\s*TypeDefIndex')
FIELD = re.compile(r'^(?:(?:public|private|protected|internal|static|readonly|const|new|volatile)\s+)*(.+?)\s+([\w<>`.$]+);\s*//')
PROPERTY = re.compile(
    r'^((?:(?:public|private|protected|internal|static|virtual|override|abstract|sealed|new)\s+)*)(.+?)\s+([\w.<>`]+)'
    r'\s*\{\s*(get;)?\s*(set;)?\s*\}')
# Abstract and extern methods end in ';' instead of '{ }'.
METHOD = re.compile(
    r'^((?:(?:public|private|protected|internal|static|virtual|override|abstract|sealed|extern|new|async|unsafe)\s+)*)'
    r'(.+?)\s+([\w.<>`$|]+?)(<[^(]*>)?\((.*)\)\s*[{;]')
NAMESPACE_LINE = '// Namespace:'


def split_params(params: str) -> list[str]:
    """Splits a parameter or argument list at its top-level commas."""
    depth, out, buf = 0, [], ''
    for ch in params:
        if ch in '<([':
            depth += 1
        elif ch in '>)]':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(buf)
            buf = ''
        else:
            buf += ch
    out.append(buf)
    return out


@dataclass
class Member:
    static: bool
    decl: str
    # Methods only.
    generic: bool = False
    arity: int = 0


@dataclass
class DumpClass:
    ns: str | None
    name: str
    base: str | None
    generic: bool
    generic_base: bool
    # 'field' and 'prop' map a name to one Member; 'method' maps a name to every overload.
    members: dict = field(default_factory=lambda: {'field': {}, 'prop': {}, 'method': defaultdict(list)})


class Dump:
    """Classes from dump.cs, keyed by (namespace, name). Nested types are named Outer.Inner."""

    def __init__(self, path: str):
        self.classes: dict[tuple[str | None, str], DumpClass] = {}
        self.by_name: dict[str, list[DumpClass]] = defaultdict(list)
        # dump.cs names bases without their namespace. il2cpp.h, written next to it, spells out
        # each concrete class's base with namespace (and generic arguments) mangled into one name.
        self.bases: dict[str, str] = {}
        header = Path(path).parent / 'il2cpp.h'
        if header.exists():
            with header.open(encoding='utf-8', errors='replace') as lines:
                for line in lines:
                    if m := re.match(r'struct (\w+)_Fields : (\w+)_Fields \{', line):
                        self.bases[m.group(1)] = m.group(2)

        namespace, cur = None, None
        with open(path, encoding='utf-8', errors='replace') as lines:
            for line in lines:
                if line.startswith(NAMESPACE_LINE):
                    namespace = line[len(NAMESPACE_LINE):].strip()
                    continue
                if m := TYPE_HEAD.match(line):
                    cur = self._add_class(namespace, line, m)
                    continue
                s = line.strip()
                if cur is None or not s or s.startswith(('//', '[')):
                    continue
                self._add_member(cur, s)

    def _add_class(self, namespace: str | None, line: str, m: re.Match) -> DumpClass:
        raw_base = m.group(3).split(',')[0].strip() if m.group(3) else None
        # The type's own name, before any base list, carries its generic parameters.
        own_name = line.split('//')[0].split(':')[0]
        cls = DumpClass(ns=namespace, name=m.group(2),
                        base=re.sub(r'<.*', '', raw_base) if raw_base else raw_base,
                        generic='<' in own_name,
                        generic_base=bool(raw_base and '<' in raw_base))
        self.classes.setdefault((namespace, cls.name), cls)
        self.by_name[cls.name].append(cls)
        return cls

    @staticmethod
    def _add_member(cls: DumpClass, s: str) -> None:
        decl = s.split('//')[0].strip()
        if (fm := FIELD.match(s)) and '(' not in decl:
            head = decl[:decl.rfind(fm.group(2))]
            cls.members['field'][fm.group(2)] = Member(static=bool(re.search(r'\b(static|const)\b', head)), decl=decl)
        elif pm := PROPERTY.match(s):
            cls.members['prop'][pm.group(3).split('.')[-1]] = Member(static='static' in pm.group(1), decl=s)
        elif mm := METHOD.match(s):
            name = mm.group(3)
            if name not in ('.ctor', '.cctor'):
                name = name.split('.')[-1]  # Explicit interface implementations: IFoo.Bar
            params = mm.group(5).strip()
            cls.members['method'][name].append(Member(static='static' in mm.group(1), decl=s.rstrip(' {};'),
                                                      generic=bool(mm.group(4)),
                                                      arity=len(split_params(params)) if params else 0))

    def find(self, namespace: str, name: str) -> DumpClass | None:
        name = name.replace('/', '.')
        if (namespace, name) in self.classes:
            return self.classes[(namespace, name)]
        # Nested types are listed under their own (often empty) namespace.
        if '.' in name and self.by_name.get(name):
            return self.by_name[name][0]
        return None

    @staticmethod
    def mangle(c: DumpClass) -> str:
        return re.sub(r'\W', '_', f"{c.ns}.{c.name}" if c.ns else c.name)

    def base_of(self, c: DumpClass) -> DumpClass | None:
        if not c.base:
            return None
        candidates = self.by_name.get(c.base.split('.')[-1], []) + self.by_name.get(c.base, [])
        # ViewController and ViewController<T> share a name; the base's own generic-ness picks one.
        candidates = [b for b in candidates if b.generic == c.generic_base] or candidates
        if mangled := self.bases.get(self.mangle(c)):
            exact = [b for b in candidates
                     if mangled == self.mangle(b) or mangled.startswith(self.mangle(b) + '_')]
            if exact:
                return max(exact, key=lambda b: len(self.mangle(b)))
        # Open generic classes have no il2cpp.h entry; fall back to the same namespace.
        same = [b for b in candidates if b.ns == c.ns]
        if same:
            return same[0]
        return candidates[0] if candidates else None

    def lookup(self, cls: DumpClass | None, kind: str, member: str):
        """The member on cls or its nearest base: a Member, or a list of overloads for 'method'."""
        # 64 levels bounds a base chain that loops back on itself.
        for _ in range(64):
            if cls is None:
                return None
            if member in cls.members[kind]:
                return cls.members[kind][member]
            cls = self.base_of(cls)
        return None


def class_blocks(path: str) -> dict[tuple[str | None, str], list[str]]:
    """Member lines per (namespace, class), without RVA/offset comments that change every build."""
    out, namespace, cur, buf = {}, None, None, []
    with open(path, encoding='utf-8', errors='replace') as lines:
        for line in lines:
            if line.startswith(NAMESPACE_LINE):
                namespace = line[len(NAMESPACE_LINE):].strip()
                continue
            if m := TYPE_HEAD.match(line):
                if cur:
                    out.setdefault(cur, buf)
                cur, buf = (namespace, m.group(2)), []
                continue
            s = line.strip()
            if cur and s and not s.startswith(('//', '/*', '|', '*/', '[')):
                buf.append(re.sub(r'\s*//.*', '', s))
    if cur:
        out.setdefault(cur, buf)
    return out


# --- the bindings in src/ ---

CLASS = r'il2cpp::Class<\s*"([^"]*)"\s*,\s*"([^"]*)"\s*,\s*"([^"]*)"\s*>'
USE = re.compile(r'(?<![\w:])(Class::)?(Get|Set|Field|SetField|Call)<\s*"([^"]+)"')
# The owner may carry a namespace: unity::Cursor::Method("SetCursor_Injected"). Signature-checked lookups name the
# signature first, which may span lines: Manager::Method<bool(int64_t, ActionQueueInstance*)>("ShouldRetry...").
TEMPLATE = r'<((?:[^<>]|<(?:[^<>]|<[^<>]*>)*>)*)>'
HOOK = re.compile(r'(?<![\w:])(?:\w+::)*?(\w+)::(?:Class::)?(?:Static)?Method(?:' + TEMPLATE
                  + r')?\(\s*"([^"]+)"\s*(?:,\s*(\d+|\{[^}]*\}))?\)')
# Member checks before installing a hook: Deployed::HasProperty<"RemovalReason", FleetRemovalReason>().
HAS = re.compile(r'(?<![\w:])(\w+)::(?:Class::)?Has(Field|Property)<\s*"([^"]+)"')
# A local name for a binding's Class: using Manager = ActionQueueManager::Class;
CLASS_ALIAS = re.compile(r'using\s+(\w+)\s*=\s*(\w+)::Class\s*;')
# Static uses through a class alias outside any binding struct: ObjectClass::Call<"Destroy">(object).
ALIAS_USE = re.compile(r'(?<![\w:])(\w+)::(Get|Set|Field|SetField|Call)<\s*"([^"]+)"')
KIND = {'Get': 'prop', 'Set': 'prop', 'Field': 'field', 'SetField': 'field', 'Call': 'method'}


def signature_arity(signature: str | None) -> str | None:
    """The parameter count of a C++ signature R(P...), as hook arities are compared: a string of digits."""
    if not signature or '(' not in signature:
        return None
    params = signature[signature.index('(') + 1:signature.rindex(')')]
    return str(len(split_params(params)) if params.strip() else 0)


def hook_use(path: str, owner: str, match: re.Match) -> tuple:
    """A hook lookup's use entry. A signature gives the arity; otherwise the explicit count or parameter list."""
    signature, member, arity = match.group(2, 3, 4)
    return (path, owner, 'hook', member, None, signature_arity(signature) or arity)


def call_arity(text: str) -> int | None:
    """Counts the arguments of the call that starts right after the template argument list."""
    close = text.find('>(')
    if close == -1:
        return None
    i, depth, args = close + 2, 1, ''
    while i < len(text) and depth:
        if text[i] == '(':
            depth += 1
        elif text[i] == ')':
            depth -= 1
        if depth:
            args += text[i]
        i += 1
    return len(split_params(args)) if args.strip() else 0


def scan_source(root: Path) -> tuple[dict[str, tuple[str, str, str]], list[tuple]]:
    """Returns ({binding name: (asm, ns, class)}, [(file, owner, kind, member, static, arity)])."""
    classes, uses = {}, []
    # os.walk order decides which file wins when two bind the same name; keep it.
    for dirpath, _, files in os.walk(root):
        if os.sep + 'proto' in dirpath:
            continue
        for f in files:
            if not f.endswith(('.h', '.cc', '.mm')):
                continue
            path = os.path.join(dirpath, f)
            with open(path, encoding='utf-8', errors='replace') as source:
                text = source.read()
            scan_file(path, text, classes, uses)
    return classes, uses


def scan_file(path: str, text: str, classes: dict, uses: list) -> None:
    aliases = set()
    # Lookups through a local alias of a binding's Class count as lookups on the binding. Aliases are
    # usually function-local and may be reused, so each lookup takes the nearest definition above it.
    alias_defs = [(m.start(), m.group(1), m.group(2)) for m in CLASS_ALIAS.finditer(text)]

    def owner_at(name, pos):
        found = name
        for start, alias, owner in alias_defs:
            if start < pos and alias == name:
                found = owner
        return found

    for m in re.finditer(r'using\s+(\w+)\s*=\s*' + CLASS, text):
        classes.setdefault(m.group(1), m.group(2, 3, 4))
        if m.group(1) != 'Class':
            aliases.add(m.group(1))
    for u in ALIAS_USE.finditer(text):
        if u.group(1) in aliases:
            kind = KIND[u.group(2)]
            arity = call_arity(text[u.end():]) if kind == 'method' else None
            uses.append((path, u.group(1), kind, u.group(3), True, arity))
    for m in re.finditer(r'^\s*struct\s+(\w+)[^;{]*\{', text, re.M):
        i, depth = m.end(), 1
        while i < len(text) and depth:
            if text[i] == '{':
                depth += 1
            elif text[i] == '}':
                depth -= 1
            i += 1
        # Nested structs name their own Class; keep their members out of the outer binding.
        body = re.sub(r'struct\s+\w+[^;{]*\{(?:[^{}]|\{[^{}]*\})*\};', '', text[m.end():i])
        cm = re.search(r'using\s+Class\s*=\s*' + CLASS, body)
        if not cm:
            continue
        classes.setdefault(m.group(1), cm.group(1, 2, 3))
        for u in USE.finditer(body):
            kind = KIND[u.group(2)]
            arity = call_arity(body[u.end():]) if kind == 'method' else None
            uses.append((path, m.group(1), kind, u.group(3), bool(u.group(1)), arity))
        for h in HOOK.finditer(body):
            if h.group(1) == 'Class':
                uses.append(hook_use(path, m.group(1), h))
    for h in HOOK.finditer(text):
        if h.group(1) != 'Class':
            uses.append(hook_use(path, owner_at(h.group(1), h.start()), h))
    for h in HAS.finditer(text):
        kind = 'field' if h.group(2) == 'Field' else 'prop'
        uses.append((path, owner_at(h.group(1), h.start()), kind, h.group(3), False, None))


# --- commands ---

def check(args: argparse.Namespace) -> None:
    dump = Dump(args.dump)
    old = Dump(args.old) if args.old else None
    bound, uses = scan_source(SRC_ROOT)
    problems, changes = set(), set()
    for path, owner, kind, member, static, arity in uses:
        if owner not in bound:
            continue
        asm, ns, name = bound[owner]
        where = f"{os.path.relpath(path, SRC_ROOT)}: {owner}"
        cls = dump.find(ns, name)
        if not cls:
            problems.add(f"{where}: class {ns}.{name} ({asm}) not found")
            continue
        info = dump.lookup(cls, 'method' if kind == 'hook' else kind, member)
        if info is None:
            problems.add(f"{where}: {kind} {member} not found on {ns}.{name} or its bases")
            continue
        if kind == 'hook':
            if arity and arity.isdigit() and not any(m.arity == int(arity) for m in info):
                problems.add(f"{where}: hook {member} has no {arity}-argument overload: "
                             + ' | '.join(m.decl for m in info))
            continue
        if kind == 'method':
            candidates = [m for m in info if not m.generic and (arity is None or m.arity == arity)]
            if not candidates:
                problems.add(f"{where}: Call<\"{member}\"> with {arity} arguments matches nothing: "
                             + ' | '.join(m.decl for m in info))
                continue
            if not any(m.static == static for m in candidates):
                problems.add(f"{where}: Call<\"{member}\"> static={static} does not match: "
                             + ' | '.join(m.decl for m in candidates))
            decls = sorted(m.decl for m in candidates)
        else:
            if info.static != static:
                problems.add(f"{where}: {kind} {member} static={static} does not match: {info.decl}")
            decls = [info.decl]
        if old and (old_cls := old.find(ns, name)):
            old_info = old.lookup(old_cls, kind, member)
            if old_info is None:
                continue
            if kind == 'method':
                old_decls = sorted(m.decl for m in old_info if not m.generic and (arity is None or m.arity == arity))
            else:
                old_decls = [old_info.decl]
            if old_decls != decls:
                changes.add(f"{where}: {ns}.{name}.{member}: {' | '.join(old_decls)}  ->  {' | '.join(decls)}")

    print(f"{len(bound)} bindings, {len(uses)} member uses")
    print(f"\n== problems ({len(problems)})")
    print('\n'.join(sorted(problems)))
    if old:
        print(f"\n== used declarations changed since the old dump ({len(changes)})")
        print('\n'.join(sorted(changes)))


def diff(args: argparse.Namespace) -> None:
    old, new = class_blocks(args.old), class_blocks(args.new)
    bound, _ = scan_source(SRC_ROOT)
    changed = 0
    for ns, name in sorted({(ns, name.replace('/', '.')) for _, ns, name in bound.values()}):
        key = (ns, name)
        if key not in old and key not in new:
            # A nested type may sit under another namespace; take the first class of that name.
            for candidate in [*old, *new]:
                if candidate[1] == name:
                    key = candidate
                    break
        before, after = old.get(key), new.get(key)
        if before is None or after is None:
            print(f"!! {ns}.{name}: in old dump={before is not None}, in new dump={after is not None}")
            continue
        if before != after:
            changed += 1
            print(f"== {ns}.{name}")
            for line in difflib.unified_diff(before, after, lineterm='', n=0):
                if not line.startswith(('---', '+++', '@@')):
                    print('   ' + line)
    print(f"{len(bound)} bindings, {changed} bound classes changed")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sub = parser.add_subparsers(required=True)
    p = sub.add_parser('check', help='check bindings against a dump')
    p.add_argument('dump')
    p.add_argument('--old', help='previous dump.cs, to list used declarations that changed')
    p.set_defaults(run=check)
    p = sub.add_parser('diff', help='diff bound classes between two dumps')
    p.add_argument('old')
    p.add_argument('new')
    p.set_defaults(run=diff)
    args = parser.parse_args()
    args.run(args)


if __name__ == '__main__':
    main()
