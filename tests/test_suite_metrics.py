#!/usr/bin/env python3
"""Report the maintained test scope and the result set of a configured tree."""

from __future__ import annotations

import argparse
from collections import Counter
import math
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


SOURCE_SUFFIXES = {".cpp", ".h", ".py", ".sh"}
TEST_REGISTRATION = re.compile(r"^\s*test\s*\(", re.MULTILINE)
NATIVE_CASE = re.compile(r"g_test_add(?:_data)?_func\s*\(")
PYTHON_CASE = re.compile(r"^\s*def\s+test_[A-Za-z0-9_]+\s*\(", re.MULTILINE)


def run(command: list[str], cwd: Path) -> str:
    """Run a read-only command and return its UTF-8 output."""
    return subprocess.check_output(command, cwd=cwd, text=True).strip()


def source_files(root: Path) -> list[Path]:
    """Return maintained test and build files, excluding generated trees."""
    files = []
    for path in (root / "tests").rglob("*"):
        if not path.is_file() or "__pycache__" in path.parts:
            continue
        if path.name == "meson.build" or path.suffix in SOURCE_SUFFIXES:
            files.append(path)
    return sorted(files)


def git_source_files(root: Path, revision: str) -> list[tuple[str, str]]:
    """Load maintained files from a Git revision without changing the tree."""
    if not checkout(root):
        raise ValueError("--revision requires a source checkout")
    names = run(
        ["git", "ls-tree", "-r", "--name-only", revision, "tests"], root
    ).splitlines()
    selected = []
    for name in names:
        path = Path(name)
        if "__pycache__" in path.parts:
            continue
        if path.name != "meson.build" and path.suffix not in SOURCE_SUFFIXES:
            continue
        selected.append((name, run(["git", "show", f"{revision}:{name}"], root)))
    return selected


def count_lines(root: Path, revision: str | None) -> int:
    """Count source lines in the maintained test/build scope."""
    if revision:
        return sum(len(content.splitlines()) for _, content in git_source_files(root, revision))
    return sum(len(path.read_text(encoding="utf-8").splitlines()) for path in source_files(root))


def current_texts(root: Path, revision: str | None) -> list[tuple[str, str]]:
    """Return the test/build texts used by source-only measurements."""
    if revision:
        return git_source_files(root, revision)
    return [
        (str(path.relative_to(root)), path.read_text(encoding="utf-8"))
        for path in source_files(root)
    ]


def source_counts(root: Path, revision: str | None) -> dict[str, int]:
    """Count textual registrations and named behavior cases."""
    texts = current_texts(root, revision)
    meson = "\n".join(content for name, content in texts if name.endswith("meson.build"))
    native = sum(len(NATIVE_CASE.findall(content)) for name, content in texts if name.endswith(".cpp"))
    python = sum(len(PYTHON_CASE.findall(content)) for name, content in texts if name.endswith(".py"))
    return {
        "textual_registrations": len(TEST_REGISTRATION.findall(meson)),
        "native_named_cases": native,
        "python_named_cases": python,
        "meaningful_scenarios": native + python,
    }


def introspect(root: Path, build_dir: Path) -> dict[str, object]:
    """Read configured test topology when Meson has produced introspection data."""
    result: dict[str, object] = {}
    if not (build_dir / "meson-private" / "coredata.dat").exists():
        return result
    try:
        tests = json.loads(run(["meson", "introspect", str(build_dir), "--tests"], root))
        targets = json.loads(run(["meson", "introspect", str(build_dir), "--targets"], root))
    except (OSError, subprocess.CalledProcessError, json.JSONDecodeError):
        return result
    result["registrations"] = len(tests)
    test_targets = [
        target
        for target in targets
        if target.get("type") == "executable"
        and (target.get("name", "").startswith("test_")
             or target.get("name") == "calculator-engine-stub")
    ]
    result["linked_executables"] = sum(
        target.get("name") != "calculator-engine-stub" for target in test_targets
    )
    result["helper_stubs"] = sum(
        target.get("name") == "calculator-engine-stub" for target in test_targets
    )
    result["registered_names"] = selection(tests)
    return result


def selection(tests):
    """Read enabled names independently of process output."""
    return [
        test["name"] if ":" in test["name"] else
        test["suite"][0].split(":", 1)[0] + ":" + test["name"]
        for test in tests
    ]


def checkout(root: Path) -> bool:
    """Require the selected directory to own its worktree metadata."""
    return (root / ".git").exists()


def reconcile(selected, lines):
    """Match one JSON record per invocation, preserving abnormal child status."""
    expected = Counter(selected)
    seen = Counter()
    outcomes = []
    issues = []
    skips = []
    total = 0.0
    start = end = None
    for number, line in enumerate(lines, 1):
        try:
            row = json.loads(line)
            name = row["name"]
            status = row["result"]
            code = row["returncode"]
            elapsed = row["duration"]
            stamp = row["starttime"]
            if (not isinstance(name, str) or not name or type(code) is not int
                    or any(type(v) not in (int, float) or not math.isfinite(v)
                           or v < 0 for v in (elapsed, stamp))):
                raise ValueError
            output = row.get("stdout", "")
            if not isinstance(output, str):
                raise ValueError
            reason = next((msg.strip() for msg in output.splitlines()
                           if "SKIP" in msg.upper()), "")
            if status == "TIMEOUT":
                result = "TIMEOUT"
            elif code < 0:
                result = f"CRASH signal {-code}"
            elif status == "SKIP" and code == 77 and reason:
                result = "SKIP " + reason
                skips.append(name)
            elif status == "OK" and code == 0 and not reason:
                result = "OK"
            elif status in ("FAIL", "ERROR") and code:
                result = f"FAIL exit {code}"
            else:
                result = f"ambiguous {status} exit {code}"
            if name not in expected:
                candidates = [
                    selected_name for selected_name in expected
                    if selected_name.rsplit(":", 1)[-1] == name
                ]
                if len(candidates) == 1:
                    name = candidates[0]
            seen[name] += 1
            outcomes.append(f"{name}={result}")
            if result != "OK":
                issues.append(outcomes[-1])
            total += elapsed
            start = stamp if start is None else min(start, stamp)
            end = max(end or 0, stamp + elapsed)
        except (ValueError, KeyError, TypeError, OverflowError):
            issues.append(f"malformed record {number}")
    for name in sorted(expected.keys() | seen.keys()):
        if seen[name] != expected[name]:
            kind = "missing" if seen[name] < expected[name] else (
                "duplicate" if name in expected else "extra")
            issues.append(f"{kind} {name} expected {expected[name]} got {seen[name]}")
    if not expected:
        issues.append("empty selection")
    return {"wall_samples": [] if start is None else [round(end - start, 3)],
            "cumulative_seconds": round(total, 3), "declared_skips": skips,
            "results": outcomes, "issues": issues}


def parse_testlog(build_dir: Path, selected):
    """Read fresh machine outcomes and retain separate native diagnostics."""
    logs = build_dir / "meson-logs"
    source = logs / "testlog.json"
    content = (logs / "testlog.txt").read_text(errors="replace") if (
        logs / "testlog.txt").exists() else ""
    report = reconcile(selected, source.read_text().splitlines() if source.exists() else [])
    for level in ("critical", "warning"):
        report["unexpected_" + level + "s"] = len(re.findall(
            rf"(?im)^.*\b{level} \*\*.*$", content))
    return report


def revision_state(root: Path) -> dict[str, object]:
    """Describe the source revision and whether the worktree is dirty."""
    if not checkout(root):
        return {"revision": "unversioned", "dirty": None}
    try:
        revision = run(["git", "rev-parse", "HEAD"], root)
        dirty = bool(run(["git", "status", "--porcelain"], root))
    except (OSError, subprocess.CalledProcessError):
        revision, dirty = "unversioned", None
    return {"revision": revision, "dirty": dirty}


def build_measurement(root: Path, build_dir: Path, revision: str | None) -> dict[str, object]:
    """Build a serializable measurement snapshot."""
    result = {
        **revision_state(root),
        "reference_environment": {
            "platform": os.uname().sysname + " " + os.uname().release,
            "machine": os.uname().machine,
            "python": sys.version.split()[0],
            "meson": shutil.which("meson") or "missing",
            "build_dir": str(build_dir),
        },
        "maintained_lines": count_lines(root, revision),
        **source_counts(root, revision),
        "test_build_footprint_bytes": build_footprint(build_dir),
    }
    result.update(introspect(root, build_dir))
    if "registered_names" in result or (build_dir / "meson-logs").exists():
        result.update(parse_testlog(build_dir, result.get("registered_names", [])))
    return result


def build_footprint(build_dir: Path) -> int:
    """Return the byte footprint of the build tree, not its filesystem."""
    if not build_dir.exists():
        return 0
    total = 0
    for path in build_dir.rglob("*"):
        if path.is_file():
            total += path.stat().st_size
    return total


def self_check(root: Path) -> None:
    """Exercise the parser against a small synthetic test result set."""
    for location in (None, root / "build" if (root / "build").exists() else root):
        with tempfile.TemporaryDirectory(dir=location) as directory:
            archive = Path(directory)
            assert revision_state(archive) == {"revision": "unversioned", "dirty": None}
            try:
                git_source_files(archive, "HEAD")
            except ValueError as exc:
                assert "--revision" in str(exc)
            else:
                raise AssertionError("archive inherited parent revision")

    def record(name, state="OK", code=0):
        return json.dumps(dict(name=name, result=state, returncode=code,
                               duration=1, starttime=100, stdout="# SKIP: missing bus"
                               if code == 77 else ""))

    good = record("sample:alpha")
    assert not reconcile(["sample:alpha"] * 2, [good, good])["issues"]
    assert not reconcile(["sample:alpha"], [record("alpha")])["issues"]
    assert reconcile(["sample:alpha"], [good])["wall_samples"] == [1]
    for lines, kind in (([], "missing"), ([good, good], "duplicate"),
                        ([record("another:alpha")], "extra"), (["{"], "malformed"),
                        (["{}"], "malformed"), ([record("sample:alpha", "OTHER")], "ambiguous")):
        assert any(kind in issue for issue in reconcile(["sample:alpha"], lines)["issues"])
    names = [f"project:case{i}" for i in range(60)]
    rows = [record(name) for name in names]
    rows[-2:] = [record(name, "TIMEOUT", -15) for name in names[-2:]]
    mixed = reconcile(names, rows)
    assert mixed["issues"] == [name + "=TIMEOUT" for name in names[-2:]]
    assert mixed["wall_samples"] == [1] and mixed["cumulative_seconds"] == 60
    for state, code, label in (("FAIL", 2, "FAIL"), ("FAIL", -6, "signal 6"),
                               ("SKIP", 77, "missing bus")):
        assert label in reconcile(["test"], [record("test", state, code)])["issues"][0]
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp)
        selected = path / "selection.json"
        observed = path / "outcomes.json"
        selected.write_text(json.dumps([{"name": "alpha", "suite": ["sample"]}]))
        for line, status in ((good, 0), (record("sample:wrong"), 1)):
            observed.write_text(line)
            child = subprocess.run([sys.executable, __file__, "--verify", selected, observed],
                                   capture_output=True, text=True)
            assert child.returncode == status, child.stderr
    assert all("__pycache__" not in str(path) for path in source_files(root))
    print("suite metrics self-check: PASS")


def main() -> int:
    """Parse command-line options and print a measurement or self-check result."""
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--build-dir", type=Path, default=None)
    parser.add_argument("--revision", default=None)
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--self-check", action="store_true")
    parser.add_argument("--verify", nargs=2, type=Path, metavar=("INVENTORY", "RESULTS"))
    args = parser.parse_args()
    if args.verify:
        inventory, outcomes = args.verify
        try:
            tests = json.loads(inventory.read_text())
            report = reconcile(selection(tests), outcomes.read_text().splitlines())
        except (OSError, KeyError, TypeError, IndexError, ValueError) as error:
            parser.error(f"invalid suite evidence: {error}")
        print(json.dumps(report, sort_keys=True))
        return int(bool(report["issues"]))
    root = args.root.resolve()
    build_dir = (args.build_dir or root / "build").resolve()
    if args.self_check:
        self_check(root)
        return 0
    if args.revision and not checkout(root):
        parser.error("--revision requires a source checkout")
    measurement = build_measurement(root, build_dir, args.revision)
    if args.json:
        print(json.dumps(measurement, indent=2, sort_keys=True))
    else:
        for key, value in measurement.items():
            print(f"{key}: {value}")
    return int(bool(measurement.get("issues") or measurement.get("unexpected_criticals")))


if __name__ == "__main__":
    raise SystemExit(main())
