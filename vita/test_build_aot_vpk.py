"""Exercise diagnostic preservation through the AOT VPK build entry point."""

from contextlib import redirect_stderr
from io import StringIO
import json
from pathlib import Path
from subprocess import TimeoutExpired
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import build_aot_vpk


class FailedConversionTests(unittest.TestCase):
    def check_build_failure(self, output, vpk_only, error, existing_destination=False):
        objects = output.with_name("objects")
        objects.mkdir()
        dispatch = objects / "dispatch.o"
        dispatch.write_bytes(b"test object")
        (objects / "aot-objects.json").write_text(json.dumps({"objects": [{
            "object": str(dispatch),
            "object_sha256": build_aot_vpk.digest(dispatch),
        }]}), encoding="utf-8")

        def run(command):
            if command[0] != "vita-elf-create":
                Path(command[command.index("-o") + 1]).write_bytes(b"linked ELF")
                return
            Path(command[2]).write_bytes(b"partial VELF")
            if existing_destination:
                failed_link = output / "failed-link"
                failed_link.mkdir()
                (failed_link / "failure.txt").write_text("previous failure", encoding="utf-8")
            raise error

        stderr = StringIO()
        with (patch.object(build_aot_vpk, "tool", side_effect=lambda sdk, name: name),
              patch.object(build_aot_vpk, "run", side_effect=run), redirect_stderr(stderr)):
            with self.assertRaises(type(error)) as raised:
                build_aot_vpk.build(output, objects, output, vpk_only=vpk_only)

        self.assertIs(raised.exception, error)
        self.assertFalse(list(output.glob("link-*")))
        self.assertFalse((output / "dsmr-aot-probe.vpk").exists())
        return stderr.getvalue()

    def test_compact_build_preserves_outputs_on_converter_timeout(self):
        with TemporaryDirectory() as temporary:
            output = Path(temporary).resolve() / "output"
            error = TimeoutExpired("vita-elf-create", 120)
            self.check_build_failure(output, True, error)
            kept = output / "failed-link"
            self.assertEqual((kept / "dsmr-aot-probe.elf").read_bytes(), b"linked ELF")
            self.assertEqual((kept / "dsmr-aot-probe.velf").read_bytes(), b"partial VELF")
            self.assertIn(str(error), (kept / "failure.txt").read_text(encoding="utf-8"))

    def test_existing_diagnostics_do_not_mask_converter_error(self):
        with TemporaryDirectory() as temporary:
            output = Path(temporary).resolve() / "output"
            result = self.check_build_failure(output, True, RuntimeError("converter failed"),
                                              existing_destination=True)
            self.assertIn("Could not preserve all link diagnostics", result)
            kept = output / "failed-link" / "failure.txt"
            self.assertEqual(kept.read_text(encoding="utf-8"), "previous failure")

    def test_regular_build_keeps_outputs_in_place(self):
        with TemporaryDirectory() as temporary:
            output = Path(temporary).resolve() / "output"
            self.check_build_failure(output, False, RuntimeError("converter failed"))
            self.assertEqual((output / "dsmr-aot-probe.elf").read_bytes(), b"linked ELF")
            self.assertEqual((output / "dsmr-aot-probe.velf").read_bytes(), b"partial VELF")
            self.assertFalse((output / "failed-link").exists())


if __name__ == "__main__":
    unittest.main()
