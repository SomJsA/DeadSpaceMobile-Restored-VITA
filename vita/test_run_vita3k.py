import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import psutil

from run_vita3k import (GUEST_RELATIVE, REPORT_RELATIVE, copy_resources, make_state,
                       parse_report, run_emulator, seed_files)


class RunnerStateTests(unittest.TestCase):
    def test_state_copies_guest_and_seeds_without_overwriting(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "source.bin"
            source.write_bytes(b"save-bytes")
            config = root / "template.yml"
            config.write_text("pref-path: template\n", encoding="utf-8")
            state = root / "fresh # state"
            make_state(state, config, source)
            self.assertEqual(json.loads((state / "config.yml").read_text().split(": ", 1)[1]),
                             str(state) + os.sep)
            (state / GUEST_RELATIVE).write_bytes(b"state change")
            self.assertEqual(source.read_bytes(), b"save-bytes")

            relative = GUEST_RELATIVE.parent / "var/Core.sb"
            spec = f"{relative}={source}"
            seeded = seed_files(state, [spec])
            self.assertEqual((state / relative).read_bytes(), b"save-bytes")
            self.assertEqual(seeded[0]["source"], str(source.resolve()))
            with self.assertRaises(FileExistsError):
                seed_files(state, [spec])
            for destination in (GUEST_RELATIVE, REPORT_RELATIVE, relative.parent / "../outside.sb"):
                with self.subTest(destination=destination), self.assertRaises(ValueError):
                    seed_files(state, [f"{destination}={source}"])

    def test_empty_probe_is_missing(self):
        with tempfile.TemporaryDirectory() as temporary:
            report = Path(temporary) / "aot-probe.txt"
            report.touch()
            self.assertEqual(parse_report(report), {"present": False})

    def test_resource_cache_is_copied_and_cannot_seed_mutable_data(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            cache = root / "cache"
            cache.mkdir()
            (cache / "font.bin").write_bytes(b"resource")
            state = root / "state"
            result = copy_resources(state, cache)
            self.assertEqual(result["files"], 1)
            copied = state / GUEST_RELATIVE.parent / "published/font.bin"
            copied.write_bytes(b"changed")
            self.assertEqual((cache / "font.bin").read_bytes(), b"resource")
            (cache / "var").mkdir()
            (cache / "var" / "save.sb").write_bytes(b"save")
            with self.assertRaises(ValueError):
                copy_resources(root / "other-state", cache)


@unittest.skipUnless(os.name == "nt", "Windows Job Object integration tests")
class RunnerProcessTests(unittest.TestCase):
    def test_reaps_child_after_parent_exits_and_preserves_unrelated_process(self):
        unrelated = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(5)"])
        try:
            self.check_cleanup(parent_tail="raise SystemExit(7)", timeout=5, expected_exit=7)
            self.assertIsNone(unrelated.poll())
        finally:
            if unrelated.poll() is None:
                unrelated.kill()
            unrelated.wait(timeout=5)

    def test_reaps_entire_job_at_timeout(self):
        self.check_cleanup(parent_tail="import time; time.sleep(15)", timeout=2, expected_exit=None)

    def check_cleanup(self, parent_tail, timeout, expected_exit):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            output = root / "stdout"
            script = (
                "import subprocess, sys\n"
                "child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(15)'])\n"
                "print(child.pid, flush=True)\n" + parent_tail
            )
            result = run_emulator([sys.executable, "-c", script], root, output, root / "stderr", timeout)
            child_pid = int(output.read_text().strip())
            # A terminated Windows process can still have a PID while handles
            # are being closed. The exit signal, rather than PID existence,
            # distinguishes it from a surviving helper.
            try:
                psutil.Process(child_pid).wait(timeout=0.5)
            except psutil.NoSuchProcess:
                pass
            self.assertEqual(result["leftover_processes"], [])
            self.assertGreater(result["peak_process_tree_rss_bytes"], 0)
            self.assertGreaterEqual(result["process_seconds"], 0)
            self.assertGreaterEqual(result["cleanup_seconds"], 0)
            self.assertAlmostEqual(result["elapsed_seconds"],
                                   result["process_seconds"] + result["cleanup_seconds"], places=2)
            self.assertEqual(result["timed_out"], expected_exit is None)
            self.assertEqual(result["exit_code"], 1 if expected_exit is None else expected_exit)


if __name__ == "__main__":
    unittest.main()
