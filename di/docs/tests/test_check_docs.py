# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

import unittest
from collections.abc import Iterable

from common.di.docs.check_docs import (
    check_deferred,
    check_errors,
    check_examples,
    check_fences,
    check_identifiers,
    check_links,
    check_vocabulary,
    declared_names,
    fences,
    region,
)

SOURCE = """\
namespace ex {
  // [doc:widget]
  struct Widget {
    int size = 1;
  };
  // [/doc:widget]
}
"""

WIDGET = """\
struct Widget {
  int size = 1;
};
"""


def doc(*blocks: str) -> str:
    return "\n".join(blocks) + "\n"


def cpp(marker: str | None, body: str) -> str:
    head = f"<!-- {marker} -->\n" if marker else ""
    return f"{head}```cpp\n{body}```"


def mermaid(marker: str | None, body: str) -> str:
    head = f"<!-- {marker} -->\n" if marker else ""
    return f"{head}```mermaid\n{body}```"


def check(
    text: str,
    goldens: dict[str, str] | None = None,
    graphs: dict[str, str] | None = None,
) -> list[str]:
    return check_fences(
        "guide/x.md", text, {"Ex.h": SOURCE}, goldens or {}, graphs or {}
    )


class FenceTest(unittest.TestCase):
    def test_fences_record_the_marker_above(self) -> None:
        found = fences(doc("# T", cpp("example: Ex.h#widget", WIDGET)))
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0].lang, "cpp")
        self.assertEqual(found[0].marker, "example: Ex.h#widget")
        self.assertEqual(found[0].body, WIDGET)

    def test_region_strips_indentation(self) -> None:
        self.assertEqual(region(SOURCE, "widget"), WIDGET)
        with self.assertRaises(KeyError):
            region(SOURCE, "missing")

    def test_cpp_fence_needs_marker(self) -> None:
        self.assertEqual(check(doc(cpp("sketch", "int x;\n"))), [])
        problems = check(doc("# T", cpp(None, "int x;\n")))
        self.assertEqual(len(problems), 1)
        self.assertIn("guide/x.md:2", problems[0])

    def test_example_must_match_region(self) -> None:
        self.assertEqual(check(doc(cpp("example: Ex.h#widget", WIDGET))), [])
        problems = check(doc(cpp("example: Ex.h#widget", "struct Other {};\n")))
        self.assertEqual(len(problems), 1)
        self.assertIn("Ex.h#widget", problems[0])
        self.assertEqual(len(check(doc(cpp("example: Ex.h#nope", WIDGET)))), 1)

    def test_golden_quote_must_match(self) -> None:
        goldens = {"unbound": "di: no binding\n  fix:  bind it\n"}
        good = doc(
            "<!-- golden: unbound -->\n```text\ndi: no binding\n  fix:  bind it\n```"
        )
        bad = doc("<!-- golden: unbound -->\n```text\ndi: other\n```")
        self.assertEqual(check(good, goldens=goldens), [])
        self.assertEqual(len(check(bad, goldens=goldens)), 1)

    def test_graph_fence_must_match_generated(self) -> None:
        graphs = {"ex.App": 'graph BT\n  n0["A"]\n'}
        good = doc(mermaid("graph: ex.App", 'graph BT\n  n0["A"]\n'))
        bad = doc(mermaid("graph: ex.App", 'graph BT\n  n0["B"]\n'))
        missing = doc(mermaid("graph: ex.Nope", "graph BT\n"))
        self.assertEqual(check(good, graphs=graphs), [])
        self.assertEqual(len(check(bad, graphs=graphs)), 1)
        self.assertEqual(len(check(missing, graphs=graphs)), 1)

    def test_mermaid_needs_known_diagram(self) -> None:
        self.assertEqual(check(doc(mermaid(None, "gantt\n  title T\n"))), [])
        self.assertEqual(check(doc(mermaid(None, "stateDiagram-v2\n  A --> B\n"))), [])
        self.assertEqual(len(check(doc(mermaid(None, 'pie\n  "a": 1\n')))), 1)

    def test_mermaid_subgraphs_balanced(self) -> None:
        good = "flowchart LR\n  subgraph A\n    x\n  end\n"
        bad = "flowchart LR\n  subgraph A\n    x\n"
        self.assertEqual(check(doc(mermaid(None, good))), [])
        self.assertEqual(len(check(doc(mermaid(None, bad)))), 1)

    def test_fence_language_must_be_known(self) -> None:
        self.assertEqual(len(check(doc("```c++\nint x;\n```"))), 1)
        self.assertEqual(len(check(doc("```\nplain\n```"))), 1)
        self.assertEqual(check(doc("```text\nplain\n```")), [])

    def test_diagnostic_text_needs_golden(self) -> None:
        self.assertEqual(len(check(doc("```text\ndi: no binding\n```"))), 1)

    def test_duplicate_region_is_ambiguous(self) -> None:
        twice = SOURCE + "  // [doc:widget]\n  int other;\n  // [/doc:widget]\n"
        problems = check_fences(
            "g.md", doc(cpp("example: Ex.h#widget", WIDGET)), {"Ex.h": twice}, {}, {}
        )
        self.assertEqual(len(problems), 1)
        self.assertIn("twice", problems[0])

    def test_gantt_section_without_colon(self) -> None:
        good = "gantt\n  dateFormat x\n  section Today (all of it)\n  a :a1, 0, 5ms\n"
        bad = "gantt\n  dateFormat x\n  section Today: all of it\n  a :a1, 0, 5ms\n"
        self.assertEqual(check(doc(mermaid(None, good))), [])
        self.assertEqual(len(check(doc(mermaid(None, bad)))), 1)

    def test_sequence_message_escapes_angle_brackets(self) -> None:
        good = "sequenceDiagram\n  A->>B: get#lt;T#gt;()\n  B-->>A: done\n"
        bad = "sequenceDiagram\n  A->>B: get<T>()\n"
        self.assertEqual(check(doc(mermaid(None, good))), [])
        self.assertEqual(len(check(doc(mermaid(None, bad)))), 1)

    def test_state_labels_escape_colons(self) -> None:
        good = (
            "stateDiagram-v2\n"
            "  classDef hot fill:#f00,color:#fff\n"
            "  %% a comment: with: colons\n"
            "  A --> B: its di#58;#58;Background joined\n"
            "  B:::hot --> C\n"
        )
        bad = (
            "stateDiagram-v2\n"
            "  A --> B: its di::Background joined\n"
            "  B : waits: forever\n"
            "  B:::hot --> C: its di::Background joined\n"
            "  styleGuide --> D: a::b\n"
        )
        self.assertEqual(check(doc(mermaid(None, good))), [])
        self.assertEqual(len(check(doc(mermaid(None, bad)))), 4)

    def test_sequence_blocks_end_without_subgraphs(self) -> None:
        body = "sequenceDiagram\n  par one\n    A->>B: x\n  end\n"
        self.assertEqual(check(doc(mermaid(None, body))), [])


class ExampleSectionTest(unittest.TestCase):
    def test_example_section_needs_code_and_diagram(self) -> None:
        good = doc(
            "### Example: wire it",
            cpp("example: Ex.h#widget", WIDGET),
            mermaid(None, "graph BT\n  n0\n"),
            "## Next",
        )
        no_diagram = doc("### Example: wire it", cpp("example: Ex.h#widget", WIDGET))
        no_code = doc("### Example: wire it", mermaid(None, "graph BT\n"))
        self.assertEqual(check_examples("g.md", good), [])
        self.assertEqual(len(check_examples("g.md", no_diagram)), 1)
        self.assertEqual(len(check_examples("g.md", no_code)), 1)


class LinkTest(unittest.TestCase):
    DOCS = {
        "README.md": "# Start\n## Why not singletons\n",
        "guide/01-first.md": "# First\n## Request shapes (vocabulary)\n",
    }

    def links(
        self, doc_name: str, text: str, existing: Iterable[str] = frozenset()
    ) -> list[str]:
        return check_links(doc_name, text, self.DOCS, set(existing))

    def test_link_to_missing_doc(self) -> None:
        self.assertEqual(self.links("README.md", "[a](guide/01-first.md)\n"), [])
        self.assertEqual(len(self.links("README.md", "[a](guide/02-none.md)\n")), 1)
        self.assertEqual(
            self.links(
                "README.md",
                "[b](../benchmarks/BASELINE.md)\n",
                {"benchmarks/BASELINE.md"},
            ),
            [],
        )

    def test_link_to_missing_anchor(self) -> None:
        self.assertEqual(
            self.links("guide/01-first.md", "[a](../README.md#why-not-singletons)\n"),
            [],
        )
        self.assertEqual(
            len(self.links("guide/01-first.md", "[a](../README.md#why)\n")), 1
        )
        self.assertEqual(len(self.links("README.md", "[a](#nope)\n")), 1)

    def test_urls_are_not_checked(self) -> None:
        self.assertEqual(self.links("README.md", "[a](https://example.com/x.md)\n"), [])

    def test_link_outside_docs(self) -> None:
        self.assertEqual(
            len(self.links("README.md", "[b](../benchmarks/NONE.md)\n")), 1
        )
        anchored = "[b](../benchmarks/BASELINE.md#runtime)\n"
        problems = self.links("README.md", anchored, {"benchmarks/BASELINE.md"})
        self.assertEqual(len(problems), 1)
        self.assertIn("anchor", problems[0])

    def test_anchor_slugs_follow_github(self) -> None:
        self.assertEqual(
            self.links(
                "README.md", "[a](guide/01-first.md#request-shapes-vocabulary)\n"
            ),
            [],
        )


class IdentifierTest(unittest.TestCase):
    HEADERS = {
        "Bind.h": (
            "namespace facebook::di {\n"
            "// Bound used to be the name of Bind.\n"
            "template <class I, class Impl, class... Mods>\n"
            "struct Bind {\n"
            "  void helper(int x);\n"
            "};\n"
            "std::string toDot(const GraphInfo& graph);\n"
            "namespace detail {\n"
            "struct Hidden {};\n"
            "} // namespace detail\n"
            "} // namespace facebook::di\n"
        ),
        "testing/TestContainer.h": (
            "namespace facebook::di::testing {\n"
            "template <class Base>\nclass TestContainer {};\n"
            "} // namespace facebook::di::testing\n"
        ),
    }

    def test_only_namespace_level_declarations_count(self) -> None:
        declared = declared_names(self.HEADERS)
        self.assertEqual(check_identifiers("g.md", "`di::toDot`\n", declared), [])
        # A member function, a detail type and a word in a comment are not
        # public di:: names.
        for name in ("helper", "Hidden", "Bound"):
            self.assertEqual(
                len(check_identifiers("g.md", f"`di::{name}`\n", declared)), 1, name
            )

    def test_namespace_split_across_lines(self) -> None:
        declared = declared_names(self.HEADERS)
        text = doc(
            cpp(None, "struct B\n    : di::testing::\n          TestContainer<A> {};\n")
        )
        self.assertEqual(check_identifiers("g.md", text, declared), [])

    def test_testing_names_live_in_testing(self) -> None:
        declared = declared_names(self.HEADERS)
        self.assertEqual(
            len(check_identifiers("g.md", "`di::TestContainer`\n", declared)), 1
        )
        self.assertEqual(
            len(check_identifiers("g.md", "`di::testing::Bind`\n", declared)), 1
        )

    def test_unknown_identifier(self) -> None:
        declared = declared_names(self.HEADERS)
        self.assertEqual(check_identifiers("g.md", "Use `di::Bind`.\n", declared), [])
        self.assertEqual(
            check_identifiers("g.md", "Use `di::testing::TestContainer`.\n", declared),
            [],
        )
        self.assertEqual(
            len(check_identifiers("g.md", "Use `di::Bound`.\n", declared)), 1
        )

    def test_identifier_in_generated_graph_ignored(self) -> None:
        declared = declared_names(self.HEADERS)
        text = doc(mermaid("graph: m.App", 'graph BT\n  n0["di::detail::X"]\n'))
        self.assertEqual(check_identifiers("g.md", text, declared), [])

    def test_deferred_multibindings_need_no_declaration(self) -> None:
        declared = declared_names(self.HEADERS)
        text = "Multibindings (`di::Add`, `di::All`) are deferred.\n"
        self.assertEqual(check_identifiers("g.md", text, declared), [])

    def test_escaped_identifier_in_mermaid_is_checked(self) -> None:
        declared = declared_names(self.HEADERS)
        label = "stateDiagram-v2\n  A --> B: its di#58;#58;{} joined\n"
        text = doc(mermaid(None, label.format("Bind")))
        self.assertEqual(check_identifiers("g.md", text, declared), [])
        text = doc(mermaid(None, label.format("Bound")))
        self.assertEqual(len(check_identifiers("g.md", text, declared)), 1)

    def test_out_of_range_entity_is_left_alone(self) -> None:
        declared = declared_names(self.HEADERS)
        text = doc(mermaid(None, "stateDiagram-v2\n  A --> B: #1114112;\n"))
        self.assertEqual(check_identifiers("g.md", text, declared), [])

    def test_identifier_in_sketch_ignored(self) -> None:
        declared = declared_names(self.HEADERS)
        text = doc(cpp("sketch", "di::Imaginary x;\n"))
        self.assertEqual(check_identifiers("g.md", text, declared), [])


class DeferredTest(unittest.TestCase):
    def test_multibindings_only_as_deferred(self) -> None:
        self.assertEqual(
            check_deferred(
                "g.md", "Multibindings (`di::Add`, `di::All`) are deferred.\n"
            ),
            [],
        )
        self.assertEqual(len(check_deferred("g.md", "Use `di::All<IHandler>`.\n")), 1)

    def test_escaped_multibinding_in_mermaid(self) -> None:
        text = doc(mermaid(None, "stateDiagram-v2\n  A --> B: di#58;#58;Add\n"))
        self.assertEqual(len(check_deferred("g.md", text)), 1)


ERRORS = """\
| Error | Where checked | Cases |
|---|---|---|
| No binding | owner TU | `unbound`, `cycle` |
| Absent read | any TU | `get_of_absent` |
"""
SOURCES = {
    "unbound": "template class facebook::di::Container<App>;\n",
    "cycle": "template class facebook::di::Container<App>;\n",
    "get_of_absent": "int use(Container<App>& c);\n",
}


class ErrorsTest(unittest.TestCase):
    def test_errors_every_case_once(self) -> None:
        cases = ["unbound", "cycle", "get_of_absent"]
        self.assertEqual(check_errors(ERRORS, cases, SOURCES), [])

    def test_errors_case_missing(self) -> None:
        cases = ["unbound", "cycle", "get_of_absent", "duplicate"]
        problems = check_errors(ERRORS, cases, SOURCES)
        self.assertEqual(len(problems), 1)
        self.assertIn("duplicate", problems[0])

    def test_errors_case_twice(self) -> None:
        text = ERRORS + "| Again | owner TU | `unbound` |\n"
        problems = check_errors(text, ["unbound", "cycle", "get_of_absent"], SOURCES)
        self.assertEqual(len(problems), 1)
        self.assertIn("unbound", problems[0])

    def test_errors_unknown_case(self) -> None:
        text = ERRORS + "| Ghost | owner TU | `ghost` |\n"
        problems = check_errors(text, ["unbound", "cycle", "get_of_absent"], SOURCES)
        self.assertEqual(len(problems), 1)
        self.assertIn("ghost", problems[0])

    def test_errors_unknown_where(self) -> None:
        text = ERRORS.replace("| owner TU |", "| somewhere |")
        problems = check_errors(text, ["unbound", "cycle", "get_of_absent"], SOURCES)
        self.assertEqual(len(problems), 1)

    def test_errors_any_tu_row_with_owner_case(self) -> None:
        text = ERRORS.replace(
            "| any TU | `get_of_absent` |", "| any TU | `get_of_absent`, `unbound` |"
        )
        text = text.replace("`unbound`, `cycle`", "`cycle`")
        problems = check_errors(text, ["unbound", "cycle", "get_of_absent"], SOURCES)
        self.assertEqual(len(problems), 1)
        self.assertIn("unbound", problems[0])

    def test_errors_extern_template_is_not_an_owner_tu(self) -> None:
        sources = dict(SOURCES)
        sources["get_of_absent"] = (
            "#include <di/ContainerImpl.h>\n"
            "extern template class facebook::di::Container<App>;\n"
            "int use(facebook::di::Container<App>& c);\n"
        )
        cases = ["unbound", "cycle", "get_of_absent"]
        self.assertEqual(check_errors(ERRORS, cases, sources), [])

    def test_errors_implicit_instantiation_is_an_owner_tu(self) -> None:
        sources = dict(SOURCES)
        sources["get_of_absent"] = (
            "#include <di/ContainerImpl.h>\n"
            "void f() { facebook::di::Container<App> c; }\n"
        )
        problems = check_errors(ERRORS, ["unbound", "cycle", "get_of_absent"], sources)
        self.assertEqual(len(problems), 1)
        self.assertIn("get_of_absent", problems[0])

    def test_errors_owner_row_with_holder_case(self) -> None:
        text = ERRORS.replace(
            "`unbound`, `cycle`", "`unbound`, `cycle`, `get_of_absent`"
        )
        text = text.replace("| Absent read | any TU | `get_of_absent` |\n", "")
        problems = check_errors(text, ["unbound", "cycle", "get_of_absent"], SOURCES)
        self.assertEqual(len(problems), 1)
        self.assertIn("get_of_absent", problems[0])


VOCAB = """\
| Name | Meaning | Used in |
|---|---|---|
| `di::Bind` | binds a key | [first](../guide/01-first.md#example-one) |
"""
GUIDES = {
    "guide/01-first.md": "### Example: One\n<!-- example: A.h#a -->\n```cpp\ndi::Bind<I, Impl> x;\n```\n",
}


class VocabularyTest(unittest.TestCase):
    def test_vocabulary_covers_names(self) -> None:
        self.assertEqual(check_vocabulary(VOCAB, GUIDES), [])

    def test_vocabulary_name_without_row(self) -> None:
        guides = {
            "guide/01-first.md": GUIDES["guide/01-first.md"].replace(
                "di::Bind<I, Impl> x;", "di::Bind<I, Impl> x;\ndi::Roots<I> r;"
            )
        }
        problems = check_vocabulary(VOCAB, guides)
        self.assertEqual(len(problems), 1)
        self.assertIn("Roots", problems[0])

    def test_vocabulary_covers_prose(self) -> None:
        guides = {
            "guide/01-first.md": GUIDES["guide/01-first.md"] + "Use `di::Roots`.\n"
        }
        problems = check_vocabulary(VOCAB, guides)
        self.assertEqual(len(problems), 1)
        self.assertIn("Roots", problems[0])

    def test_vocabulary_skips_deferred_sketches_and_graphs(self) -> None:
        guides = {
            "guide/01-first.md": GUIDES["guide/01-first.md"]
            + "Multibindings (`di::Add`) are deferred.\n"
            + "<!-- sketch -->\n```cpp\ndi::Imaginary x;\n```\n"
            + '<!-- graph: m.App -->\n```mermaid\ngraph BT\n  n0["di::SelectorOf"]\n```\n'
            + "```cpp\nstruct B : di::testing::\n    TestBase<M> {};\n```\n"
        }
        self.assertEqual(check_vocabulary(VOCAB, guides), [])

    def test_vocabulary_covers_escaped_mermaid_names(self) -> None:
        guides = {
            "guide/01-first.md": GUIDES["guide/01-first.md"]
            + "```mermaid\nstateDiagram-v2\n  A --> B: di#58;#58;Roots\n```\n"
        }
        problems = check_vocabulary(VOCAB, guides)
        self.assertEqual(len(problems), 1)
        self.assertIn("Roots", problems[0])

    def test_vocabulary_row_without_link(self) -> None:
        text = VOCAB.replace("[first](../guide/01-first.md#example-one)", "nowhere")
        problems = check_vocabulary(text, GUIDES)
        self.assertEqual(len(problems), 1)
        self.assertIn("Bind", problems[0])
