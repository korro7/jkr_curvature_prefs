from __future__ import annotations

import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parent


class MakefileContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.makefile = (ROOT / "Makefile").read_text(encoding="utf-8")

    def test_build_errors_are_not_globally_ignored(self) -> None:
        global_ignore = re.search(r"(?m)^\s*\.IGNORE\s*:\s*(?:#.*)?$", self.makefile)
        self.assertIsNone(global_ignore)

    def test_install_requires_a_successful_build(self) -> None:
        install_rule = re.search(r"(?m)^install\s*:\s*([^\n#]*)", self.makefile)
        self.assertIsNotNone(install_rule)
        self.assertIn("dll", install_rule.group(1).split())

    def test_compiler_and_dependency_contract_is_explicit(self) -> None:
        self.assertRegex(self.makefile, r"(?m)^CXXFLAGS\s*=.*-std=c\+\+11")
        self.assertIn("-MMD", self.makefile)
        self.assertRegex(self.makefile, r"(?m)^-include\s+\$\(DEP\)")


if __name__ == "__main__":
    unittest.main()
