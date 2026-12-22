#!/usr/bin/env python3
"""Build and run a bounded AOT probe using daily or milestone budgets."""
from __future__ import annotations

import argparse
from contextlib import redirect_stdout
import json
import os
from pathlib import Path
import shutil
import sys

from aot_budget import TIERS
from build_aot_vpk import build
from run_vita3k import run


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tier", choices=TIERS, default="daily")
    parser.add_argument("--sdk", type=Path, required=not bool(os.environ.get("VITASDK")),
                        default=Path(os.environ["VITASDK"]) if os.environ.get("VITASDK") else None)
    parser.add_argument("--objects", type=Path, required=True)
    parser.add_argument("--bindings", type=Path)
    parser.add_argument("--build-output", type=Path, required=True)
    parser.add_argument("--vpk-only", action="store_true",
                        help="retain only the VPK and build report in the build directory")
    parser.add_argument("--trace-pc-ring", action="store_true",
                        help="record the last 65536 guest dispatch entries")
    parser.add_argument("--state", type=Path, required=True)
    parser.add_argument("--config-template", type=Path, required=True)
    parser.add_argument("--guest-memory", type=Path, required=True)
    emulator = shutil.which("Vita3K")
    parser.add_argument("--vita3k", type=Path, required=emulator is None,
                        default=Path(emulator) if emulator else None)
    parser.add_argument("--resource-cache", type=Path)
    parser.add_argument("--seed-file", action="append", default=[], metavar="DEST=SOURCE")
    args = parser.parse_args()
    budget = TIERS[args.tier]

    try:
        with redirect_stdout(sys.stderr):
            built = build(args.sdk, args.objects, args.build_output, args.bindings,
                          call_budget=budget["calls"], vpk_only=args.vpk_only,
                          trace_pc_ring=args.trace_pc_ring)
        args.vpk = Path(built["vpk"])
        args.timeout = budget["timeout"]
        report = run(args)
        probe = report["probe"]
        remaining_ticks = probe.get("ticks")
        start_ticks = built["tick_counter_start"]
        report.update({"budget_tier": args.tier, "budget_calls": budget["calls"],
                       "budget_ticks": built["tick_budget"],
                       "tick_counter_start": start_ticks,
                       "ticks_consumed": (start_ticks - remaining_ticks
                                          if isinstance(remaining_ticks, int) and 0 <= remaining_ticks <= start_ticks
                                          else None),
                       "budget_exhausted": (probe.get("status") == 0 and
                                            probe.get("calls", 0) >= budget["calls"])})
        report_path = args.state.resolve() / "run-report.json"
        report_path.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    except (OSError, RuntimeError, ValueError) as exc:
        parser.error(str(exc))
    print(json.dumps(report, ensure_ascii=False, indent=2))
    return 2 if report["timed_out"] or report["leftover_processes"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
