# SPDX-License-Identifier: MIT AND Apache-2.0
# Existing code through a6620be9e3e6fbc4a06244686d971b6e6ce754a9: MIT (LICENSE-MIT).
# Modified 2026-12-28: game notice fixtures and install checks are Apache-2.0.
"""Exercise the game's third-party source notice install rule without native targets."""

from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
NOTICE = "cmake/licenses/SOURCES.txt"
INSTALL_RULES = "game/app/CMakeLists.txt"
INSTALL_PROJECT = r'''cmake_minimum_required(VERSION 3.22)
project(GameDocumentConsumer LANGUAGES NONE)
file(STRINGS "${SYMOCRAFT_REPOSITORY_ROOT}/game/app/CMakeLists.txt"
    document_rules REGEX "^install\\(FILES .*cmake/licenses/SOURCES[.]txt")
list(LENGTH document_rules rule_count)
if(NOT rule_count EQUAL 1)
    message(FATAL_ERROR "Review the game's source notice installation rule.")
endif()
cmake_language(EVAL CODE "${document_rules}")
'''


class DocumentConsumerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cmake = shutil.which("cmake")
        if cls.cmake is None:
            raise RuntimeError("CMake is required to exercise document installation.")

    def setUp(self):
        output = ROOT / "out"
        output.mkdir(exist_ok=True)
        self.temporary = tempfile.TemporaryDirectory(prefix="document-consumers-", dir=output)
        self.root = Path(self.temporary.name).resolve()
        if not self.root.is_relative_to(output.resolve()):
            raise RuntimeError("The isolated fixture must stay inside workspace out.")
        self.addCleanup(self.temporary.cleanup)
        self.project = self.root / "install project"
        self.project.mkdir()
        (self.project / "CMakeLists.txt").write_text(INSTALL_PROJECT, encoding="utf-8")

    def configure(self, repository):
        self.build = self.root / "build"
        configured = subprocess.run(
            [self.cmake, "-S", str(self.project), "-B", str(self.build),
             f"-DSYMOCRAFT_REPOSITORY_ROOT={repository.as_posix()}"],
            capture_output=True, text=True, encoding="utf-8", timeout=60,
        )
        self.assertEqual(configured.returncode, 0, configured.stdout + configured.stderr)

    def install(self):
        self.destination = self.root / "installed \u5b89\u88c5 package"
        return subprocess.run(
            [self.cmake, "--install", str(self.build), "--prefix", str(self.destination)],
            capture_output=True, text=True, encoding="utf-8", timeout=60,
        )

    def fixture_repository(self):
        repository = self.root / "source \u6d4b\u8bd5"
        cmake_source = repository / INSTALL_RULES
        cmake_source.parent.mkdir(parents=True)
        cmake_source.write_bytes((ROOT / INSTALL_RULES).read_bytes())
        return repository

    def assert_notice_installed(self, repository):
        self.configure(repository)
        installed = self.install()
        self.assertEqual(installed.returncode, 0, installed.stdout + installed.stderr)
        self.assertEqual((self.destination / "licenses/SOURCES.txt").read_bytes(),
                         (repository / NOTICE).read_bytes())

    def test_game_installs_notice_verbatim(self):
        self.assert_notice_installed(ROOT)

    def test_game_notice_needs_no_documentation_tree(self):
        repository = self.fixture_repository()
        source = repository / NOTICE
        source.parent.mkdir(parents=True)
        source.write_bytes((ROOT / NOTICE).read_bytes())
        self.assertFalse((repository / "docs").exists())
        self.assert_notice_installed(repository)

    def test_missing_notice_still_fails_install(self):
        repository = self.fixture_repository()
        self.configure(repository)
        installed = self.install()
        self.assertNotEqual(installed.returncode, 0)
        self.assertFalse((self.destination / "licenses/SOURCES.txt").exists())
        self.assertIn("SOURCES.txt", installed.stdout + installed.stderr)


if __name__ == "__main__":
    unittest.main()
