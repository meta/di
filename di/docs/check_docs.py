# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Checks that keep the facebook::di docs true to the code.

Every code fence is either a copy of a marked region of a compiled example or
an explicit sketch; graph diagrams are copies of the graphs the examples
generate; quoted diagnostics are copies of the compile-fail goldens.
"""

from __future__ import annotations

import posixpath
import re
import textwrap
from dataclasses import dataclass

MERMAID_TYPES = (
    "graph",
    "flowchart",
    "sequenceDiagram",
    "stateDiagram-v2",
    "classDiagram",
    "gantt",
)
FENCE_LANGUAGES = ("cpp", "mermaid", "text")
WHERE_CHECKED = (
    "recipe site",
    "owner TU",
    "unit owner TU",
    "test TU",
    "any TU",
    "runtime",
)


@dataclass(frozen=True)
class Fence:
    lang: str
    body: str
    # The `<!-- ... -->` comment on the line directly above the fence.
    marker: str | None
    line: int
    end_line: int


_MARKER = re.compile(r"^\s*<!--\s*(.*?)\s*-->\s*$")


def fences(text: str) -> list[Fence]:
    lines = text.splitlines()
    found: list[Fence] = []
    i = 0
    while i < len(lines):
        opening = lines[i].strip()
        if not opening.startswith("```"):
            i += 1
            continue
        lang = opening[3:].strip()
        marker_match = _MARKER.match(lines[i - 1]) if i > 0 else None
        end = i + 1
        while end < len(lines) and lines[end].strip() != "```":
            end += 1
        body_lines = lines[i + 1 : end]
        body = "\n".join(body_lines) + ("\n" if body_lines else "")
        found.append(
            Fence(
                lang,
                body,
                marker_match.group(1) if marker_match else None,
                i + 1,
                end + 1,
            )
        )
        i = end + 1
    return found


def region(source: str, name: str) -> str:
    lines = source.splitlines()
    begin = f"// [doc:{name}]"
    end = f"// [/doc:{name}]"
    starts = [i for i, line in enumerate(lines) if line.strip() == begin]
    if not starts:
        raise KeyError(name)
    if len(starts) > 1:
        raise ValueError(name)
    stops = [i for i, line in enumerate(lines) if line.strip() == end]
    stop = next((i for i in stops if i > starts[0]), None)
    if stop is None:
        raise KeyError(name)
    body = "\n".join(lines[starts[0] + 1 : stop]) + "\n"
    return textwrap.dedent(body)


def _prose(text: str) -> list[tuple[int, str]]:
    """(line number, line) for every line outside code fences."""
    inside: set[int] = set()
    for f in fences(text):
        inside.update(range(f.line, f.end_line + 1))
    return [
        (n, line)
        for n, line in enumerate(text.splitlines(), start=1)
        if n not in inside
    ]


def _check_cpp(doc: str, f: Fence, sources: dict[str, str]) -> list[str]:
    where = f"{doc}:{f.line}"
    if f.marker == "sketch":
        return []
    if f.marker is None or not f.marker.startswith("example:"):
        return [
            f"{where}: a cpp fence needs `<!-- example: FILE#REGION -->` or `<!-- sketch -->`"
        ]
    target = f.marker.removeprefix("example:").strip()
    file, _, name = target.partition("#")
    if file not in sources:
        return [f"{where}: no example file {file}"]
    try:
        expected = region(sources[file], name)
    except KeyError:
        return [f"{where}: no region {target}"]
    except ValueError:
        return [f"{where}: region {target} appears twice"]
    if f.body != expected:
        return [f"{where}: fence differs from {target}"]
    return []


# State-diagram statements whose `:` is not a label separator, and comments.
_STATE_STATEMENT = re.compile(
    r"^(?:classDef|class|style|state|accTitle|accDescr)\b|^%%"
)
# `A:::hot` applies a class to a state.
_STATE_CLASS = re.compile(r":::\w+")


def _check_mermaid(doc: str, f: Fence, graphs: dict[str, str]) -> list[str]:
    where = f"{doc}:{f.line}"
    problems = []
    first = next((line.strip() for line in f.body.splitlines() if line.strip()), "")
    if not first.startswith(MERMAID_TYPES):
        problems.append(f"{where}: unknown mermaid diagram `{first}`")
    lines = [line.strip() for line in f.body.splitlines()]
    opened = sum(1 for line in lines if line.startswith("subgraph"))
    closed = sum(1 for line in lines if line == "end")
    # Only flowcharts close blocks with `end` for subgraphs alone.
    if first.startswith(("graph", "flowchart")) and opened != closed:
        problems.append(f"{where}: {opened} subgraph(s) but {closed} end(s)")
    # Mermaid ends a gantt section title at `:` and reads a raw `<` in a
    # sequence message as markup; both render wrong without an error.
    if first.startswith("gantt"):
        problems += [
            f"{where}: gantt section `{line}` may not contain `:`"
            for line in lines
            if line.startswith("section") and ":" in line
        ]
    if first.startswith("sequenceDiagram"):
        problems += [
            f"{where}: escape `<`/`>` as `#lt;`/`#gt;` in `{line}`"
            for line in lines
            if ":" in line and re.search(r"[<>]", line.partition(":")[2])
        ]
    # A state diagram's transition label, state description or note ends at
    # its first `:`; a second `:` (as in `di::X`) fails to parse on the page.
    if first.startswith("stateDiagram"):
        problems += [
            f"{where}: escape `:` as `#58;` in `{line}`"
            for line in lines
            if not _STATE_STATEMENT.match(line)
            and ":" in _STATE_CLASS.sub("", line).partition(":")[2]
        ]
    if f.marker and f.marker.startswith("graph:"):
        name = f.marker.removeprefix("graph:").strip()
        if name not in graphs:
            problems.append(f"{where}: no generated graph {name}")
        elif f.body != graphs[name]:
            problems.append(f"{where}: diagram differs from generated graph {name}")
    return problems


def check_fences(
    doc: str,
    text: str,
    sources: dict[str, str],
    goldens: dict[str, str],
    graphs: dict[str, str],
) -> list[str]:
    problems: list[str] = []
    for f in fences(text):
        if f.lang not in FENCE_LANGUAGES:
            problems.append(
                f"{doc}:{f.line}: fence language `{f.lang}` is not one of {FENCE_LANGUAGES}"
            )
        elif f.lang == "cpp":
            problems += _check_cpp(doc, f, sources)
        elif f.lang == "mermaid":
            problems += _check_mermaid(doc, f, graphs)
        elif f.marker and f.marker.startswith("golden:"):
            case = f.marker.removeprefix("golden:").strip()
            if case not in goldens:
                problems.append(f"{doc}:{f.line}: no golden {case}")
            elif f.body != goldens[case]:
                problems.append(f"{doc}:{f.line}: quote differs from golden {case}")
        elif f.body.lstrip().startswith("di:"):
            problems.append(
                f"{doc}:{f.line}: a quoted diagnostic needs `<!-- golden: CASE -->`"
            )
    return problems


_HEADING = re.compile(r"^(#{1,6})\s+(.*?)\s*$")


def check_examples(doc: str, text: str) -> list[str]:
    """Every `### Example:` section shows compiled code and a diagram."""
    headings = [
        (n, m.group(1), m.group(2))
        for n, line in _prose(text)
        if (m := _HEADING.match(line))
    ]
    all_fences = fences(text)
    problems = []
    for i, (n, level, title) in enumerate(headings):
        if level != "###" or not title.startswith("Example:"):
            continue
        stop = next((h for h, lv, _ in headings[i + 1 :] if len(lv) <= 3), float("inf"))
        inside = [f for f in all_fences if n < f.line < stop]
        has_code = any(
            f.lang == "cpp" and (f.marker or "").startswith("example:") for f in inside
        )
        has_diagram = any(f.lang == "mermaid" for f in inside)
        if not has_code:
            problems.append(f"{doc}:{n}: example without a compiled code fence")
        if not has_diagram:
            problems.append(f"{doc}:{n}: example without a diagram")
    return problems


def slug(heading: str) -> str:
    text = heading.strip().lower()
    text = re.sub(r"[^\w\- ]", "", text)
    return text.replace(" ", "-")


def anchors(text: str) -> set[str]:
    seen: dict[str, int] = {}
    out = set()
    for _, line in _prose(text):
        m = _HEADING.match(line)
        if not m:
            continue
        base = slug(m.group(2))
        count = seen.get(base, 0)
        seen[base] = count + 1
        out.add(base if count == 0 else f"{base}-{count}")
    return out


_LINK = re.compile(r"\[[^\]]*\]\(([^)\s]+)\)")


def check_links(
    doc: str, text: str, docs: dict[str, str], existing: set[str]
) -> list[str]:
    problems = []
    for n, line in _prose(text):
        for target in _LINK.findall(line):
            if re.match(r"^[a-z]+:", target):
                continue
            path, _, anchor = target.partition("#")
            where = f"{doc}:{n}"
            if not path:
                resolved = doc
            else:
                resolved = posixpath.normpath(
                    posixpath.join(posixpath.dirname(doc), path)
                )
            if resolved.startswith("../"):
                outside = resolved.removeprefix("../")
                if outside not in existing:
                    problems.append(f"{where}: no file {target}")
                elif anchor:
                    problems.append(
                        f"{where}: anchor {target} outside docs/ cannot be checked"
                    )
                continue
            if resolved not in docs:
                problems.append(f"{where}: no doc {target}")
            elif anchor and anchor not in anchors(docs[resolved]):
                problems.append(f"{where}: no anchor {target}")
    return problems


_DECLARATIONS = (
    re.compile(r"\b(?:struct|class|union|concept)\s+([A-Za-z_]\w*)"),
    re.compile(r"\benum\s+(?:class\s+)?([A-Za-z_]\w*)"),
    re.compile(r"\busing\s+([A-Za-z_]\w*)\s*="),
    re.compile(r"\bconstexpr\b[^=;(]*?\b([A-Za-z_]\w*)\s*(?:=|<|\{)"),
    # A function: an unqualified name after its return type. Excludes
    # out-of-line members (`Container<M>::build(`) and calls in initializers.
    re.compile(r"[\w>&*\]]\s+([A-Za-z_]\w*)\s*\("),
)
_NOT_NAMES = frozenset(
    "alignas alignof decltype noexcept requires sizeof static_assert "
    "operator return if for while switch".split()
)
# The namespaces whose names the docs may spell `di::X` and `di::testing::X`.
_PUBLIC_NAMESPACES = {"facebook::di": "", "facebook::di::testing": "testing::"}
_CODE_NOISE = re.compile(
    r"""//[^\n]*|/\*.*?\*/|R"([^(\s]*)\(.*?\)\1"|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'"""
    r"|^\s*#(?:[^\n]*\\\n)*[^\n]*",
    re.DOTALL | re.MULTILINE,
)
_NAMESPACE_OPEN = re.compile(r"\b(?:inline\s+)?namespace\s*([\w:]*)\s*$")


def _without_template_heads(code: str) -> str:
    """Drops every `template <...>` so its parameter names are not taken for
    declarations."""
    out = []
    i = 0
    for m in re.finditer(r"\btemplate\s*<", code):
        if m.start() < i:
            continue
        out.append(code[i : m.start()])
        depth = 0
        j = m.end() - 1
        while j < len(code):
            depth += {"<": 1, ">": -1}.get(code[j], 0)
            j += 1
            if depth == 0:
                break
        i = j
    out.append(code[i:])
    return " ".join(out)


def _namespace_level_text(header: str) -> dict[str, str]:
    """Per enclosing namespace, the header's text outside any class, function
    or initializer body, with comments, literals, directives and template
    heads removed."""
    code = _without_template_heads(_CODE_NOISE.sub(" ", header))
    namespaces: list[str] = []
    # One entry per open brace: whether it opened a namespace.
    blocks: list[bool] = []
    out: dict[str, list[str]] = {}
    statement = 0
    for i, ch in enumerate(code):
        if ch not in "{};":
            continue
        at_namespace_level = all(blocks)
        if at_namespace_level:
            out.setdefault("::".join(namespaces), []).append(code[statement:i] + ";")
        if ch == "{":
            m = _NAMESPACE_OPEN.search(code[statement:i])
            if m and at_namespace_level:
                namespaces.append(m.group(1) or "<anon>")
                blocks.append(True)
            else:
                blocks.append(False)
        elif ch == "}" and blocks and blocks.pop():
            namespaces.pop()
        statement = i + 1
    return {path: "".join(parts) for path, parts in out.items()}


def declared_names(headers: dict[str, str]) -> set[str]:
    """`X` for every name declared directly in facebook::di, and `testing::X`
    for facebook::di::testing."""
    names: set[str] = set()
    for text in headers.values():
        for path, code in _namespace_level_text(text).items():
            prefix = _PUBLIC_NAMESPACES.get(path)
            if prefix is None:
                continue
            if prefix:
                # The namespace itself, for `di::testing::` at a line break.
                names.add(prefix.removesuffix("::"))
            for pattern in _DECLARATIONS:
                names.update(
                    prefix + name
                    for name in pattern.findall(code)
                    if name not in _NOT_NAMES
                )
    return names


_DI_NAME = re.compile(r"\bdi::((?:testing::)?[A-Za-z_]\w*)")
_MERMAID_ENTITY = re.compile(r"#(\d+);")


def _decode_entity(m: re.Match[str]) -> str:
    code = int(m.group(1))
    return chr(code) if code <= 0x10FFFF else m.group(0)


def _lines(text: str) -> list[tuple[int, str]]:
    """The doc's numbered lines, with Mermaid's numeric entities decoded inside
    mermaid fences, so that `di#58;#58;X` reads as `di::X`."""
    in_mermaid: set[int] = set()
    for f in fences(text):
        if f.lang == "mermaid":
            in_mermaid.update(range(f.line, f.end_line + 1))
    return [
        (
            n,
            _MERMAID_ENTITY.sub(_decode_entity, line) if n in in_mermaid else line,
        )
        for n, line in enumerate(text.splitlines(), start=1)
    ]


def check_identifiers(doc: str, text: str, declared: set[str]) -> list[str]:
    # Sketches are not code, and generated graphs are the library's output.
    skipped: set[int] = set()
    for f in fences(text):
        if f.marker == "sketch" or (f.marker or "").startswith("graph:"):
            skipped.update(range(f.line, f.end_line + 1))
    problems = []
    for n, line in _lines(text):
        if n in skipped:
            continue
        # Deferred features are named before they exist (see check_deferred).
        deferred = "deferred" in line.lower()
        for name in _DI_NAME.findall(line):
            if deferred and name in ("Add", "All"):
                continue
            if name not in declared:
                problems.append(f"{doc}:{n}: `di::{name}` is not declared")
    return problems


_MULTIBINDING = re.compile(r"\bdi::(?:Add|All)\b")


def check_deferred(doc: str, text: str) -> list[str]:
    return [
        f"{doc}:{n}: multibindings appear only as deferred"
        for n, line in _lines(text)
        if _MULTIBINDING.search(line) and "deferred" not in line.lower()
    ]


def _table_rows(text: str) -> list[tuple[int, list[str], list[str]]]:
    """(line, header cells, row cells) for every body row of every table."""
    rows = []
    header: list[str] = []
    for n, line in _prose(text):
        stripped = line.strip()
        if not stripped.startswith("|"):
            header = []
            continue
        cells = [c.strip() for c in stripped.strip("|").split("|")]
        if all(re.fullmatch(r":?-+:?", c) for c in cells):
            continue
        if not header:
            header = cells
            continue
        rows.append((n, header, cells))
    return rows


_EXPLICIT_INSTANTIATION = re.compile(
    r"^\s*template\s+class\s+facebook::di::", re.MULTILINE
)
_EXTERN_INSTANTIATION = re.compile(
    r"^\s*extern\s+template\s+class\s+facebook::di::", re.MULTILINE
)
# The headers that carry a module's analysis and diagnostics.
_ANALYSIS_HEADER = re.compile(
    r"^\s*#include\s+[<\"]common/di/(?:\w+/)*(?:\w*Impl|Graph)\.h[>\"]",
    re.MULTILINE,
)


def _is_owner_tu(source: str) -> bool:
    """Whether a case analyzes its module: it instantiates the container
    explicitly, or includes the analysis and does not declare the
    instantiation extern (so using the container instantiates it)."""
    if _EXPLICIT_INSTANTIATION.search(source):
        return True
    return bool(_ANALYSIS_HEADER.search(source)) and not _EXTERN_INSTANTIATION.search(
        source
    )


def check_errors(
    errors_md: str, cases: list[str], sources: dict[str, str]
) -> list[str]:
    """Every case is listed exactly once, under where it is really checked."""
    seen: dict[str, int] = {}
    problems = []
    for n, header, cells in _table_rows(errors_md):
        if header[-1] != "Cases":
            continue
        where = dict(zip(header, cells)).get("Where checked", "")
        if where not in WHERE_CHECKED:
            problems.append(f"Errors.md:{n}: unknown place `{where}`")
        for case in re.findall(r"`([a-z0-9_]+)`", cells[-1]):
            seen[case] = seen.get(case, 0) + 1
            if case not in cases:
                problems.append(f"Errors.md:{n}: no case `{case}`")
            elif where == "any TU" and _is_owner_tu(sources.get(case, "")):
                problems.append(
                    f"Errors.md:{n}: `{case}` is an owner TU, so it cannot show any TU"
                )
            elif where == "owner TU" and not _is_owner_tu(sources.get(case, "")):
                problems.append(
                    f"Errors.md:{n}: `{case}` is not an owner TU, so the check is not owner-only"
                )
    problems += [f"Errors.md: `{c}` is not listed" for c in cases if c not in seen]
    problems += [
        f"Errors.md: `{c}` is listed {k} times" for c, k in seen.items() if k > 1
    ]
    return problems


def _names_used(text: str) -> set[str]:
    """The di:: names a doc uses, outside sketches, generated graphs and lines
    about deferred features."""
    skipped: set[int] = set()
    for f in fences(text):
        if f.marker == "sketch" or (f.marker or "").startswith("graph:"):
            skipped.update(range(f.line, f.end_line + 1))
    used: set[str] = set()
    for n, line in _lines(text):
        if n not in skipped and "deferred" not in line.lower():
            used.update(_DI_NAME.findall(line))
    return used - {prefix.removesuffix("::") for prefix in _PUBLIC_NAMESPACES.values()}


def check_vocabulary(vocab_md: str, guides: dict[str, str]) -> list[str]:
    """Every name the guides use has a row that links to a guide."""
    used: set[str] = set()
    for text in guides.values():
        used |= _names_used(text)
    rows: set[str] = set()
    problems = []
    for n, _, cells in _table_rows(vocab_md):
        names = _DI_NAME.findall(cells[0])
        rows.update(names)
        if names and not any("](../guide/" in c for c in cells):
            problems.append(f"Vocabulary.md:{n}: `di::{names[0]}` links to no guide")
    problems += [
        f"Vocabulary.md: `di::{name}` has no row" for name in sorted(used - rows)
    ]
    return problems
