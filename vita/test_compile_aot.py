"""Content-addressed reuse tests for the external AOT object cache."""
from __future__ import annotations

import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import compile_aot


class CompileReuseTests(unittest.TestCase):
    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.generated = self.root / "generated"
        self.generated.mkdir()
        (self.generated / "changed.c").write_text("old translation", encoding="utf-8")
        (self.generated / "same.c").write_text("stable translation", encoding="utf-8")
        (self.generated / "coverage.json").write_text(
            json.dumps({"generated_sources": ["changed.c", "same.c"], "guest_sha256": "00"}),
            encoding="utf-8",
        )
        self.header_digest = "old header"
        patches = (
            patch.object(compile_aot, "tool", return_value="arm-vita-eabi-gcc"),
            patch.object(compile_aot, "compiler_context", side_effect=lambda compiler, flags, timeout: flags),
            patch.object(compile_aot, "preprocessed_digest", side_effect=self.preprocess),
            patch.object(compile_aot, "run", side_effect=self.compile),
        )
        for mocked in patches:
            mocked.start()
            self.addCleanup(mocked.stop)
        self.previous = self.root / "previous"
        compile_aot.compile_batch(self.root, self.generated, self.previous, opt_level="O1")

    def preprocess(self, command: list[str], output: Path, timeout: int) -> str:
        return compile_aot.digest(Path(command[-1])) + self.header_digest

    def compile(self, command: list[str], timeout: int) -> None:
        source = Path(command[command.index("-c") + 1])
        Path(command[command.index("-o") + 1]).write_bytes(source.read_bytes())

    def test_changed_source_is_recompiled_and_unchanged_object_is_hardlinked(self) -> None:
        (self.generated / "changed.c").write_text("new translation", encoding="utf-8")
        output = self.root / "output"
        report = compile_aot.compile_batch(self.root, self.generated, output,
                                           previous=self.previous, opt_level="O1")
        self.assertEqual(report["compiled"], ["changed.c"])
        self.assertEqual(report["reused"], ["same.c"])
        self.assertTrue((output / "objects" / "same.o").samefile(self.previous / "objects" / "same.o"))
        self.assertEqual((output / "objects" / "changed.o").read_bytes(), b"new translation")
        self.assertEqual((self.previous / "objects" / "changed.o").read_bytes(), b"old translation")

    def test_interrupted_batch_reuses_only_completed_objects(self) -> None:
        interrupted = self.root / "interrupted"

        def fail_second_compile(command: list[str], timeout: int) -> None:
            self.compile(command, timeout)
            if Path(command[-1]).name == "same.o":
                raise RuntimeError("compiler interrupted")

        with patch.object(compile_aot, "run", side_effect=fail_second_compile):
            with self.assertRaisesRegex(RuntimeError, "compiler interrupted"):
                compile_aot.compile_batch(self.root, self.generated, interrupted, opt_level="O1")
        self.assertFalse((interrupted / "aot-objects.json").exists())
        output = self.root / "resumed"
        report = compile_aot.compile_batch(self.root, self.generated, output,
                                           previous=interrupted, opt_level="O1")
        self.assertEqual(report["reused"], ["changed.c"])
        self.assertEqual(report["compiled"], ["same.c"])
        self.assertTrue((output / "aot-objects.json").is_file())
        self.assertFalse((output / "aot-objects.partial.json").exists())

    def test_header_or_compile_flag_changes_invalidate_cache(self) -> None:
        for cause, header, optimization in (("header", "new header", "O1"),
                                            ("flags", "old header", "O2")):
            with self.subTest(cause=cause):
                self.header_digest = header
                report = compile_aot.compile_batch(self.root, self.generated, self.root / cause,
                                                   previous=self.previous, opt_level=optimization)
                self.assertEqual(report["compiled"], ["changed.c", "same.c"])
                self.assertEqual(report["reused"], [])


if __name__ == "__main__":
    unittest.main()
