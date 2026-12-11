# Copyright (c) Meta Platforms, Inc. and affiliates.
#
# This source code is licensed under the MIT license found in the
# LICENSE file in the root directory of this source tree.

"""Every doc under docs/ against the library it documents."""

import json
import unittest
from pathlib import Path

from common.di.docs.check_docs import (
    check_deferred,
    check_errors,
    check_examples,
    check_fences,
    check_identifiers,
    check_links,
    check_vocabulary,
    declared_names,
)

# Not resolve(): it would follow the link tree back to the source directory,
# which has no genrule outputs.
HERE = Path(__file__).absolute().parent
ROOT = HERE / "resources"


def read_tree(prefix: str, pattern: str) -> dict[str, str]:
    base = ROOT / prefix
    return {str(p.relative_to(base)): p.read_text() for p in sorted(base.glob(pattern))}


class DocsTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.docs = read_tree("docs", "**/*.md")
        cls.sources = read_tree("docs/examples", "*")
        cls.goldens = {
            Path(name).stem: text
            for name, text in read_tree("negative/golden", "*.txt").items()
        }
        cls.graphs = json.loads((ROOT / "graphs.json").read_text())
        cls.headers = read_tree("headers", "**/*.h")
        cls.manifest = json.loads((ROOT / "negative/manifest.json").read_text())
        cls.cases = {
            Path(name).stem: text
            for name, text in read_tree("negative/cases", "*.cpp").items()
        }
        cls.existing = {
            f"benchmarks/{name}" for name in read_tree("benchmarks", "*.md")
        }

    def test_every_doc_passes(self) -> None:
        declared = declared_names(self.headers)
        problems = []
        for name, text in self.docs.items():
            problems += check_fences(
                name, text, self.sources, self.goldens, self.graphs
            )
            problems += check_examples(name, text)
            problems += check_links(name, text, self.docs, self.existing)
            problems += check_identifiers(name, text, declared)
            problems += check_deferred(name, text)
        self.assertEqual(problems, [])

    def test_readme_indexes_every_guide_and_reference(self) -> None:
        readme = self.docs["README.md"]
        missing = [
            name
            for name in self.docs
            if name != "README.md" and f"({name}" not in readme
        ]
        self.assertEqual(missing, [])

    def test_readme_states_compiler_floor(self) -> None:
        readme = self.docs["README.md"]
        floor = readme.find("clang >= 21")
        self.assertGreaterEqual(floor, 0)
        first_code = readme.find("```cpp")
        self.assertTrue(first_code < 0 or floor < first_code)

    def test_errors_cover_every_case(self) -> None:
        cases = self.manifest["di"] + list(self.manifest["clang"])
        self.assertEqual(
            check_errors(self.docs["reference/Errors.md"], cases, self.cases), []
        )

    def test_vocabulary_covers_guides(self) -> None:
        guides = {n: t for n, t in self.docs.items() if n.startswith("guide/")}
        self.assertEqual(
            check_vocabulary(self.docs["reference/Vocabulary.md"], guides), []
        )
