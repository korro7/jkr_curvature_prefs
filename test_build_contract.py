from __future__ import annotations

import os
import re
import subprocess
import tempfile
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


class WindowsBuildContractTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.project = (
            ROOT / "jkr_src_2010_10" / "jkr_src_2010_10.vcxproj"
        ).read_text(encoding="utf-8")
        cls.batch = (ROOT / "vs_compile_jkr.bat").read_text(encoding="utf-8")

    def test_visual_studio_project_uses_configurable_sdk_root(self) -> None:
        self.assertNotRegex(
            self.project,
            r"(?i)<AdditionalIncludeDirectories>\s*[A-Z]:\\",
        )
        self.assertIn(
            r"$(EDEM_SDK_DIR)\src\Api\ContactModels",
            self.project,
        )
        self.assertIn('Name="ValidateEdemSdk"', self.project)
        self.assertIn(
            '<PlatformToolset Condition="\'$(PlatformToolset)\'==\'\'">v140</PlatformToolset>',
            self.project,
        )
        self.assertIn(
            '<WindowsTargetPlatformVersion Condition="\'$(WindowsTargetPlatformVersion)\'==\'\'">',
            self.project,
        )

    def test_batch_uses_configurable_sdk_root_and_explicit_dll_output(self) -> None:
        self.assertNotRegex(self.batch, r"(?i)[A-Z]:\\Program Files\\")
        self.assertRegex(self.batch, r"(?i)if\s+not\s+defined\s+EDEM_SDK_DIR")
        self.assertIn(
            'if not defined JKR_DLL_NAME set "JKR_DLL_NAME=jkr_src_2010_10.dll"',
            self.batch,
        )
        self.assertIn(r'/OUT:"%OUTPUT_DIR%\%JKR_DLL_NAME%"', self.batch)
        self.assertRegex(self.batch, r"(?i)(?:call\s+)?link\s+/nologo\s+/DLL")
        self.assertIn(r"%~dp0", self.batch)

    def test_batch_fails_cleanly_when_sdk_root_is_missing(self) -> None:
        env = os.environ.copy()
        env.pop("EDEM_SDK_DIR", None)
        completed = subprocess.run(
            ["cmd.exe", "/d", "/c", str(ROOT / "vs_compile_jkr.bat")],
            cwd=ROOT,
            env=env,
            capture_output=True,
            text=True,
            timeout=10,
            check=False,
        )
        self.assertNotEqual(0, completed.returncode)
        self.assertIn("EDEM_SDK_DIR", completed.stdout + completed.stderr)

    def test_batch_propagates_compiler_failure_without_creating_a_dll(self) -> None:
        with tempfile.TemporaryDirectory(prefix="jkr-build-contract-") as temp_dir:
            temp = Path(temp_dir)
            sdk_root = temp / "sdk root"
            (sdk_root / "src" / "Api" / "ContactModels").mkdir(parents=True)
            tools_dir = temp / "fake tools"
            tools_dir.mkdir()
            (tools_dir / "cl.cmd").write_text(
                "@echo off\r\nexit /b 23\r\n",
                encoding="ascii",
            )
            (tools_dir / "link.cmd").write_text(
                "@echo off\r\nexit /b 0\r\n",
                encoding="ascii",
            )
            output_dir = temp / "output dir"

            env = os.environ.copy()
            env["EDEM_SDK_DIR"] = str(sdk_root)
            env["JKR_OUTPUT_DIR"] = str(output_dir)
            env["PATH"] = str(tools_dir) + os.pathsep + env.get("PATH", "")
            completed = subprocess.run(
                ["cmd.exe", "/d", "/c", str(ROOT / "vs_compile_jkr.bat")],
                cwd=ROOT,
                env=env,
                capture_output=True,
                text=True,
                timeout=10,
                check=False,
            )

            self.assertEqual(23, completed.returncode)
            self.assertFalse((output_dir / "jkr_src_2010_10.dll").exists())


if __name__ == "__main__":
    unittest.main()
