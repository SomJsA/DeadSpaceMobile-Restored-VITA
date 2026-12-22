from contextlib import redirect_stdout
from io import StringIO
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import psutil

import run_aot_tier
from aot_budget import TICK_COUNTER_START

from run_vita3k import (GUEST_RELATIVE, REPORT_RELATIVE, SHADER_COMPILER_RELATIVE,
                       copy_resources, make_state, parse_report, run_emulator, seed_files)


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

    def test_shader_compiler_is_the_only_allowed_ur0_seed(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = root / "module.suprx"
            source.write_bytes(b"fixture")
            state = root / "state"
            seed_files(state, [f"{SHADER_COMPILER_RELATIVE}={source}"])
            copied = state / SHADER_COMPILER_RELATIVE
            self.assertEqual(copied.read_bytes(), b"fixture")
            copied.write_bytes(b"changed")
            self.assertEqual(source.read_bytes(), b"fixture")
            with self.assertRaises(ValueError):
                seed_files(state, [f"ur0/data/other.suprx={source}"])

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


class TierBudgetTests(unittest.TestCase):
    def test_profiles_measure_ticks_without_an_independent_limit(self):
        for tier, calls, seconds in (("daily", 7_000_000, 40), ("milestone", 12_000_000, 75)):
            with self.subTest(tier=tier), tempfile.TemporaryDirectory() as temporary:
                state = Path(temporary)
                args = ["run_aot_tier.py", "--tier", tier, "--sdk", temporary,
                        "--objects", temporary, "--build-output", temporary,
                        "--state", temporary, "--config-template", temporary,
                        "--guest-memory", temporary, "--vita3k", temporary]
                vpk_only = tier == "daily"
                if vpk_only:
                    args.extend(("--vpk-only", "--trace-pc-ring"))
                probe = {"status": 0, "calls": calls, "ticks": TICK_COUNTER_START - 15_000_001}
                report = {"probe": probe, "timed_out": False, "leftover_processes": []}
                built = {"vpk": str(state / "test.vpk"), "tick_budget": None,
                         "tick_counter_start": TICK_COUNTER_START}
                with (patch.object(sys, "argv", args),
                      patch.object(run_aot_tier, "build", return_value=built) as build,
                      patch.object(run_aot_tier, "run", return_value=report) as run,
                      redirect_stdout(StringIO())):
                    self.assertEqual(run_aot_tier.main(), 0)
                self.assertEqual(build.call_args.kwargs, {"call_budget": calls, "vpk_only": vpk_only,
                                                         "trace_pc_ring": vpk_only})
                self.assertEqual(run.call_args.args[0].timeout, seconds)
                saved = json.loads((state / "run-report.json").read_text(encoding="utf-8"))
                self.assertIsNone(saved["budget_ticks"])
                self.assertEqual(saved["ticks_consumed"], 15_000_001)
                self.assertTrue(saved["budget_exhausted"])

    def test_timeout_preserves_report_without_a_probe(self):
        with tempfile.TemporaryDirectory() as temporary:
            state = Path(temporary)
            args = ["run_aot_tier.py", "--sdk", temporary, "--objects", temporary,
                    "--build-output", temporary, "--state", temporary,
                    "--config-template", temporary, "--guest-memory", temporary,
                    "--vita3k", temporary]
            report = {"probe": {"present": False}, "timed_out": True, "leftover_processes": []}
            built = {"vpk": str(state / "fixture.vpk"), "tick_budget": None,
                     "tick_counter_start": TICK_COUNTER_START}
            with (patch.object(sys, "argv", args),
                  patch.object(run_aot_tier, "build", return_value=built),
                  patch.object(run_aot_tier, "run", return_value=report),
                  redirect_stdout(StringIO())):
                self.assertEqual(run_aot_tier.main(), 2)
            saved = json.loads((state / "run-report.json").read_text(encoding="utf-8"))
            self.assertTrue(saved["timed_out"])
            self.assertIsNone(saved["ticks_consumed"])
            self.assertEqual(saved["budget_calls"], 7_000_000)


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
