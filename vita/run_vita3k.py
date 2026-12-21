#!/usr/bin/env python3
"""Run one VPK in fresh Windows Vita3K state. Requires psutil."""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time

import psutil

from windows_job import WindowsJob

GUEST_RELATIVE = Path("ux0/data/DeadSpaceMobileRestored/guest-memory.bin")
REPORT_RELATIVE = Path("ux0/data/DeadSpaceMobileRestored/aot-probe.txt")
SHADER_COMPILER_RELATIVE = Path("ur0/data/libshacccg.suprx")
REPO_ROOT = Path(__file__).resolve().parents[1]
LAUNCHER = (
    "import subprocess, sys\n"
    "if sys.stdin.buffer.read(1) != b'1':\n"
    "    sys.exit(125)\n"
    "sys.exit(subprocess.call(sys.argv[1:], stdin=subprocess.DEVNULL))\n"
)


def digest(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            h.update(block)
    return h.hexdigest()


def make_state(state: Path, template: Path, guest_memory: Path | None) -> None:
    if state == REPO_ROOT or REPO_ROOT in state.parents:
        raise ValueError("state directory must be outside the repository")
    if state.exists() and any(state.iterdir()):
        raise FileExistsError(f"state directory must be new or empty: {state}")
    config = template.read_text(encoding="utf-8")
    replacement = json.dumps(str(state) + os.sep, ensure_ascii=False)
    config, count = re.subn(r"(?m)^pref-path:.*$", lambda _: "pref-path: " + replacement, config)
    if count != 1:
        raise ValueError(f"expected one pref-path entry in {template}, got {count}")
    state.mkdir(parents=True, exist_ok=True)
    with (state / "config.yml").open("x", encoding="utf-8") as stream:
        stream.write(config)
    if guest_memory is not None:
        copy_input(guest_memory, state / GUEST_RELATIVE)


def copy_input(source: Path, target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    with source.open("rb") as src, target.open("xb") as dst:
        shutil.copyfileobj(src, dst)


def seed_files(state: Path, specs: list[str]) -> list[dict[str, object]]:
    """Copy explicit read-only resources into a fresh state, never back to source."""
    seeded = []
    for spec in specs:
        destination, separator, source_text = spec.partition("=")
        if not separator or not destination or not source_text:
            raise ValueError(f"expected DEST=SOURCE seed, got {spec!r}")
        relative = Path(destination)
        data_dir = GUEST_RELATIVE.parent
        if (relative.anchor
                or (data_dir not in relative.parents and relative != SHADER_COMPILER_RELATIVE)
                or any(part == ".." or ":" in part or part.endswith((" ", "."))
                       or Path(part).is_reserved() for part in relative.parts)
                or relative in (GUEST_RELATIVE, REPORT_RELATIVE)):
            raise ValueError(f"invalid application data seed destination: {destination}")
        source = Path(source_text).resolve()
        if not source.is_file():
            raise FileNotFoundError(str(source))
        target = state / relative
        if state not in target.resolve().parents:
            raise ValueError(f"seed destination leaves the state directory: {destination}")
        copy_input(source, target)
        seeded.append({"state_path": str(target), "source": str(source), "sha256": digest(target)})
    return seeded


def copy_resources(state: Path, cache: Path) -> dict[str, object]:
    source = cache.resolve(strict=True)
    target_root = state / GUEST_RELATIVE.parent / "published"
    if not source.is_dir():
        raise NotADirectoryError(str(source))
    if source == target_root or source in target_root.parents:
        raise ValueError("resource cache cannot contain the destination")
    files = 0
    logical_bytes = 0
    for path in sorted(source.rglob("*")):
        if path.is_symlink() or source not in path.resolve().parents:
            raise ValueError(f"resource entry leaves the cache: {path}")
        if path.is_file():
            relative = path.relative_to(source)
            if relative.parts[0].casefold() == "var":
                raise ValueError("resource cache must exclude mutable published/var data")
            target = target_root / relative
            copy_input(path, target)
            files += 1
            logical_bytes += target.stat().st_size
    return {"source": str(source), "state_path": str(target_root), "files": files,
            "logical_bytes": logical_bytes}


def parse_report(path: Path) -> dict[str, object]:
    if not path.is_file():
        return {"present": False}
    with path.open(encoding="utf-8", errors="replace") as stream:
        first = stream.readline()
    if not first.strip():
        return {"present": False}
    fields = dict(re.findall(r"(\w+)=([^\s]+)", first))
    result: dict[str, object] = {"present": True, "fields": fields}
    for key in ("status", "calls", "ticks", "svc", "image_loaded", "binding_hits",
                "objc", "gl", "audio", "file", "other", "exit"):
        if key in fields and re.fullmatch(r"-?\d+", fields[key]):
            result[key] = int(fields[key])
    return result


def total_rss(pids: list[int]) -> int:
    total = 0
    for pid in pids:
        try:
            total += psutil.Process(pid).memory_info().rss
        except (psutil.NoSuchProcess, psutil.AccessDenied):
            pass
    return total


def run_emulator(command: list[str], cwd: Path, stdout_path: Path, stderr_path: Path,
                 timeout: float) -> dict[str, object]:
    started = time.monotonic()
    deadline = started + timeout
    timed_out = False
    peak_rss = 0
    with (WindowsJob() as job, stdout_path.open("xb") as out, stderr_path.open("xb") as err):
        # The helper cannot start the emulator until it has joined the job.
        proc = subprocess.Popen([sys.executable, "-c", LAUNCHER, *command], cwd=cwd,
                                stdin=subprocess.PIPE, stdout=out, stderr=err,
                                creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            job.add(proc.pid)
            with proc.stdin as gate:
                gate.write(b"1")
            while (returncode := proc.poll()) is None:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    timed_out = True
                    break
                peak_rss = max(peak_rss, total_rss(job.pids()))
                time.sleep(min(0.025, remaining))
        finally:
            cleanup_started = time.monotonic()
            if proc.stdin and not proc.stdin.closed:
                proc.stdin.close()
            # Keep process ownership in the kernel even if the launcher exited.
            if job.pids():
                job.terminate()
            elif proc.poll() is None:
                proc.kill()  # Assignment failed before the launch gate opened.
            cleanup_deadline = time.monotonic() + 5
            while (remaining_pids := job.pids()) and time.monotonic() < cleanup_deadline:
                time.sleep(0.025)
            try:
                proc.wait(timeout=max(0, cleanup_deadline - time.monotonic()))
                if timed_out:
                    returncode = proc.returncode
            except subprocess.TimeoutExpired:
                if proc.pid not in remaining_pids:
                    remaining_pids.append(proc.pid)
    finished = time.monotonic()
    return {
        "elapsed_seconds": round(finished - started, 3), "timeout_seconds": timeout,
        "process_seconds": round(cleanup_started - started, 3),
        "cleanup_seconds": round(finished - cleanup_started, 3),
        "timed_out": timed_out, "exit_code": returncode,
        "peak_process_tree_rss_bytes": peak_rss,
        "leftover_processes": [{"pid": pid} for pid in remaining_pids],
    }


def run(args: argparse.Namespace) -> dict[str, object]:
    if os.name != "nt":
        raise ValueError("this runner requires Windows Job Objects")
    exe, vpk, state = args.vita3k.resolve(), args.vpk.resolve(), args.state.resolve()
    guest_memory = args.guest_memory.resolve() if args.guest_memory else None
    for required in (exe, vpk, args.config_template, guest_memory):
        if required is None:
            continue
        if not required.is_file():
            raise FileNotFoundError(str(required))
    if args.timeout <= 0 or not math.isfinite(args.timeout):
        raise ValueError("timeout must be finite and positive")
    make_state(state, args.config_template, guest_memory)
    resource_cache = getattr(args, "resource_cache", None)
    resources = copy_resources(state, resource_cache) if resource_cache is not None else None
    seeded = seed_files(state, args.seed_file)
    stdout_path, stderr_path = state / "vita3k-stdout.log", state / "vita3k-stderr.log"
    command = [str(exe), "-f", "-c", str(state / "config.yml"), "--keep-config",
               "--frontend", "sdl", str(vpk)]
    vpk_sha256 = digest(vpk)
    guest_sha256 = digest(state / GUEST_RELATIVE) if guest_memory else None
    execution = run_emulator(command, exe.parent, stdout_path, stderr_path, args.timeout)
    result: dict[str, object] = {
        "schema": 1, "command": command, "state": str(state),
        "vpk": str(vpk), "vpk_sha256": vpk_sha256,
        "guest_memory": str(guest_memory) if guest_memory else None,
        "guest_sha256": guest_sha256, **execution,
        "stdout": str(stdout_path), "stderr": str(stderr_path),
        "seeded_files": seeded,
        "resources": resources,
        "probe": parse_report(state / REPORT_RELATIVE),
    }
    (state / "run-report.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")
    return result


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    vita3k = shutil.which("Vita3K")
    parser.add_argument("--vita3k", type=Path, required=vita3k is None,
                        default=Path(vita3k) if vita3k else None)
    parser.add_argument("--vpk", type=Path, required=True)
    parser.add_argument("--state", type=Path, required=True)
    parser.add_argument("--config-template", type=Path, required=True)
    parser.add_argument("--guest-memory", type=Path)
    parser.add_argument("--seed-file", action="append", default=[], metavar="DEST=SOURCE",
                        help="copy a file under ux0/data/DeadSpaceMobileRestored or the shader compiler "
                             "at ur0/data/libshacccg.suprx into the new state")
    parser.add_argument("--resource-cache", type=Path, help="copy a prepared published resource directory")
    parser.add_argument("--timeout", type=float, default=25.0)
    args = parser.parse_args()
    try:
        result = run(args)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return 2 if result["timed_out"] or result["leftover_processes"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
