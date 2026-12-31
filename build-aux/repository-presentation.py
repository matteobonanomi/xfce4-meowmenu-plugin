#!/usr/bin/env python3
"""Check release-facing repository text for stale internal presentation."""

import argparse
import hashlib
import os
import re
import subprocess
from collections import Counter
from pathlib import Path


TEXT_SUFFIXES = {
    "", ".c", ".cc", ".cpp", ".h", ".in", ".md", ".py", ".sh",
    ".xml", ".yml", ".yaml", ".po", ".pot", ".build", ".spec", ".txt",
    ".meowpreset", ".1", ".svg",
}
DISCLOSURE_FILES = {"README.md", "docs/ai-policy.md"}
ASSISTANCE_TERMS = re.compile(
    r"\b(?:AI|LLMs?|(?i:coding[-\s]+agents?|artificial intelligence|"
    r"large language models?))\b"
)
VERSION_RE = re.compile(r"\d+\.\d+\.\d+(?:-rc\d+)?")
TOP_NEWS_RE = re.compile(
    r"^\s*(?P<version>\d+\.\d+\.\d+(?:-rc\d+)?)\s+"
    r"\(\d{4}-\d{2}-\d{2}\)\s*$"
)
CURRENT_VERSION_FILES = (
    "debian/changelog",
    "dist/rpm/xfce4-meowmenu-plugin.spec",
    "dist/arch/PKGBUILD",
    ".github/SECURITY.md",
    ".github/ISSUE_TEMPLATE/bug-report.yml",
    ".github/ISSUE_TEMPLATE/compatibility-report.yml",
    "data/metainfo/io.github.matteobonanomi.xfce4-meowmenu-plugin.metainfo.xml",
)
CURRENT_GUIDANCE_FILES = (
    "README.md",
    "RELEASING.md",
    ".github/SECURITY.md",
    ".github/ISSUE_TEMPLATE/bug-report.yml",
    ".github/ISSUE_TEMPLATE/compatibility-report.yml",
    "docs",
    "dist/arch/README.md",
    "build-aux/arch/README.md",
    "dev/docs/ci.md",
)
RETIRED_GUIDANCE_RE = re.compile(
    r"(?i)one-time reset|resets exactly once|reset each pre-1\.0|"
    r"legacy[- ]key|sidebar-position\s*=\s*(?:top|bottom)|"
    r"retired (?:layout|sidebar|grid)|\brelease[-\s]+candidates?\b|\bRCs?\d*\b|"
    r"\bunstable\s+(?:releases?|versions?)\b|\bregular\s+0\.x\.x\b|0\.x\.y\b"
)
SELF_EXCLUDES = {
    "build-aux/repository-presentation.py",
    "tests/test_repository_presentation.py",
}
FALLBACK_EXCLUDED_DIRS = {
    ".agents",
    ".claude",
    ".codex",
    ".git",
    ".idea",
    ".logs",
    ".specify",
    ".vscode",
    ".venv",
    "__pycache__",
    "_build",
    "bin",
    "build",
    "obj",
    "out",
    "venv",
}
FALLBACK_EXCLUDED_FILES = {".codex", "AGENTS.md", "CLAUDE.md"}
MAINTAINER_MARKDOWN = {"dev/docs/ci.md"}
WORKFLOW_RESIDUE = "tests/fixtures/repository_presentation_residue.txt"
WORKFLOW_FORBIDDEN = (
    ("private workflow path", re.compile(r"\.(?:specify|agents)/")),
    ("workflow document", re.compile(
        r"\b(?:contracts/[A-Za-z0-9_.-]+|spec|plan|tasks|research|"
        r"data-model|quickstart)\.md\b"
    )),
    ("workflow identifier", re.compile(
        r"\bRF-(?:\d{2,3}|[A-Z][A-Z0-9-]*)\b|"
        r"\bmilestone[- ]?\d{3}\b|\brender-invariants\b|"
        r"\bTODO-INTEGRATION\b"
    )),
)
TEST_SOURCE_REFERENCE_RE = re.compile(r"\btest_[A-Za-z0-9_-]+\.cpp\b")
LOCALIZATION_ASSISTANCE_RE = re.compile(
    r"\b(?:AI|LLM|machine(?:[- ](?:assisted|translated|generated))?|"
    r"automated|automatically)\b[^.!?\n]{0,100}\b(?:translat\w*|"
    r"locali[sz]\w*|languages?)\b|"
    r"\b(?:translat\w*|locali[sz]\w*|languages?)\b"
    r"[^.!?\n]{0,100}\b(?:AI|LLM|machine(?:[- ](?:assisted|translated|"
    r"generated))?|automated|automatically)\b",
    re.IGNORECASE,
)
AUTOMATED_FLUENCY_RE = re.compile(
    r"\b(?:automated|automatically|AI|LLM|machine[- ]generated)\b"
    r"[^.!?\n]{0,100}\b(?:fluent(?:ly)?|fluency|linguistic(?:ally)? "
    r"approved|language quality)\b|"
    r"\b(?:fluent(?:ly)?|fluency|linguistic(?:ally)? approved|"
    r"language quality)\b[^.!?\n]{0,100}\b(?:automated|automatically|"
    r"AI|LLM|machine[- ]generated)\b",
    re.IGNORECASE,
)
NEGATED_CLAIM_RE = re.compile(
    r"\b(?:not|never|no|cannot|can't|doesn't|don't|do not|does not|"
    r"isn't|aren't|are not)\b",
    re.IGNORECASE,
)


def fallback_repository_files(root: Path):
    """Walk source text while pruning private and generated trees."""
    for current, directories, filenames in os.walk(root):
        current_path = Path(current)
        kept = []
        for directory in directories:
            candidate = current_path / directory
            private_docs = current_path == root / "dev" and directory == "docs"
            meson_output = (candidate / "meson-private").is_dir()
            if (
                    directory not in FALLBACK_EXCLUDED_DIRS
                    and not private_docs
                    and not meson_output):
                kept.append(directory)
        directories[:] = sorted(kept)
        for filename in sorted(filenames):
            path = current_path / filename
            relative = path.relative_to(root).as_posix()
            if (
                    relative not in FALLBACK_EXCLUDED_FILES
                    and path.suffix in TEXT_SUFFIXES
                    and path.is_file()):
                yield relative, path


def repository_files(root: Path):
    """List cached and new non-ignored text files in the current worktree."""
    try:
        # A release archive can sit under an ignored build directory.
        # Only a checkout root owns its inventory, including linked worktrees.
        if not (root / ".git").exists():
            raise FileNotFoundError
        result = subprocess.run(
            [
                "git", "ls-files", "--cached", "--others",
                "--exclude-standard", "-z",
            ],
            cwd=root,
            check=False,
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
        )
    except OSError:
        result = None

    if result is not None and result.returncode == 0:
        tracked = {
            raw.decode("utf-8") for raw in result.stdout.split(b"\0") if raw
        }
        tracked.update(
            relative for relative in MAINTAINER_MARKDOWN
            if (root / relative).is_file()
        )
        for relative in sorted(tracked):
            path = root / relative
            if path.is_file() and path.suffix in TEXT_SUFFIXES:
                yield relative, path
        return

    discovered = dict(fallback_repository_files(root))
    for relative in MAINTAINER_MARKDOWN:
        path = root / relative
        if path.is_file():
            discovered[relative] = path
    yield from ((relative, discovered[relative])
                for relative in sorted(discovered))


def current_version(root: Path):
    """Read the canonical version from the first NEWS entry."""
    news = root / "NEWS"
    for line in news.read_text(encoding="utf-8").splitlines():
        match = TOP_NEWS_RE.match(line)
        if match:
            return match.group("version")
        if line.strip():
            break
    return None


def native_versions(version):
    """Return the package-native spellings for a NEWS version."""
    if "-rc" not in version:
        return {
            "debian": f"{version}-1",
            "rpm": version,
            "arch": version,
        }
    base, number = version.rsplit("-rc", maxsplit=1)
    return {
        "debian": f"{base}~rc{number}-1",
        "rpm": f"{base}~rc{number}",
        "arch": f"{base}rc{number}",
    }


def current_state_violations(root: Path):
    """Check current package metadata and public guidance without scanning history."""
    errors = []
    version = current_version(root)
    if version is None:
        return ["NEWS: malformed top release entry"]
    native = native_versions(version)

    patterns = {
        "debian/changelog": (r"^xfce4-meowmenu-plugin \(([^)]+)\)", "debian"),
        "dist/rpm/xfce4-meowmenu-plugin.spec": (
            r"^Version:\s+(\S+)",
            "rpm",
        ),
        "dist/arch/PKGBUILD": (r"^pkgver=(\S+)", "arch"),
    }
    for relative, (pattern, key) in patterns.items():
        path = root / relative
        if not path.is_file():
            continue
        match = re.search(pattern, path.read_text(encoding="utf-8"), re.MULTILINE)
        if match is None or match.group(1) != native[key]:
            found = match.group(1) if match else "missing"
            errors.append(
                f"{relative}: current version {found} does not match NEWS {native[key]}"
            )

    rpm = root / "dist/rpm/xfce4-meowmenu-plugin.spec"
    if rpm.is_file():
        rpm_match = re.search(
            r"^%global upstream_version\s+(\S+)",
            rpm.read_text(encoding="utf-8"),
            re.MULTILINE,
        )
        if rpm_match is None or rpm_match.group(1) != version:
            errors.append(f"{rpm}: upstream version does not match NEWS {version}")

    arch = root / "dist/arch/PKGBUILD"
    if arch.is_file():
        arch_match = re.search(
            r"^_upstream_version=(\S+)",
            arch.read_text(encoding="utf-8"),
            re.MULTILINE,
        )
        if arch_match is None or arch_match.group(1) != version:
            errors.append(f"{arch}: upstream version does not match NEWS {version}")

    for relative in CURRENT_VERSION_FILES:
        path = root / relative
        if not path.is_file():
            continue
        content = path.read_text(encoding="utf-8")
        if relative.endswith(".xml"):
            values = re.findall(r'<release\s+version="([^"]+)"', content)
        else:
            values = VERSION_RE.findall(content)
        for value in values:
            if value not in {version, "1.0.0"}:
                errors.append(f"{relative}: stale current version {value}")

    for relative in CURRENT_GUIDANCE_FILES:
        paths = [root / relative] if "." in Path(relative).name else sorted(
            (root / relative).glob("*.md")
        )
        for path in paths:
            if not path.is_file():
                continue
            match = RETIRED_GUIDANCE_RE.search(path.read_text(encoding="utf-8"))
            if match:
                errors.append(f"{path.relative_to(root)}: retired current guidance: {match.group(0)}")
    return errors


def normalized_fingerprint(line):
    """Hash line content independently of indentation and repeated spacing."""
    normalized = " ".join(line.split())
    return hashlib.sha256(normalized.encode("utf-8")).hexdigest()


def po_message_body(content):
    """Return active PO entries after the translator-owned catalog header."""
    lines = content.splitlines(keepends=True)
    header_seen = False
    for index, line in enumerate(lines):
        if line.strip() == 'msgid ""':
            header_seen = True
        elif header_seen and line.startswith('msgid "'):
            return "".join(lines[index:]), index
    return content, 0


def misplaced_disclosure(relative, content):
    """Check where assistance is discussed without prescribing the wording."""
    return relative not in DISCLOSURE_FILES and bool(ASSISTANCE_TERMS.search(content))


def localization_claim_violations(relative, content):
    """Reject public claims about assisted locale text or automated fluency."""
    line_offset = 0
    if relative.startswith("po/") and relative.endswith(".po"):
        content, line_offset = po_message_body(content)
    errors = []
    for label, expression in (
        ("localization assistance provenance", LOCALIZATION_ASSISTANCE_RE),
        ("automated fluent-quality claim", AUTOMATED_FLUENCY_RE),
    ):
        # Editors may describe translation assistance in either disclosure.
        if relative in DISCLOSURE_FILES and expression is LOCALIZATION_ASSISTANCE_RE:
            continue
        for match in expression.finditer(content):
            if label == "automated fluent-quality claim":
                sentence_start = max(
                    content.rfind(mark, 0, match.start()) for mark in ".!?"
                ) + 1
                sentence_endings = [
                    ending for mark in ".!?"
                    if (ending := content.find(mark, match.end())) >= 0
                ]
                sentence_end = min(sentence_endings, default=len(content))
                if NEGATED_CLAIM_RE.search(content[sentence_start:sentence_end]):
                    continue
            line = line_offset + content.count("\n", 0, match.start()) + 1
            errors.append(f"{relative}:{line}: {label}: {match.group(0)}")
    return errors


def workflow_residue(root: Path):
    """Load bounded containment references allowed by normalized content."""
    residue = {}
    fixture = root / WORKFLOW_RESIDUE
    if not fixture.is_file():
        return residue
    for line in fixture.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#"):
            continue
        relative, fingerprint, count = line.split("\t")
        residue[(relative, fingerprint)] = int(count)
    return residue


def workflow_reference_violations(root: Path):
    """Reject internal workflow text and references to absent test sources."""
    errors = []
    permitted = workflow_residue(root)
    found = Counter()

    for relative, path in repository_files(root):
        if relative in SELF_EXCLUDES or relative == WORKFLOW_RESIDUE:
            continue
        content = path.read_text(encoding="utf-8", errors="replace")
        for line_number, line in enumerate(content.splitlines(), start=1):
            fingerprint = normalized_fingerprint(line)
            residue_key = (relative, fingerprint)
            matches = [
                (label, match.group(0))
                for label, expression in WORKFLOW_FORBIDDEN
                for match in expression.finditer(line)
            ]
            if matches and residue_key in permitted:
                found[residue_key] += 1
                if found[residue_key] <= permitted[residue_key]:
                    matches = []
            for label, value in matches:
                errors.append(f"{relative}:{line_number}: {label}: {value}")

            for match in TEST_SOURCE_REFERENCE_RE.finditer(line):
                name = match.group(0)
                if not (root / name).is_file() and not (root / "tests" / name).is_file():
                    errors.append(
                        f"{relative}:{line_number}: nonexistent test source: {name}"
                    )

    for key, expected in permitted.items():
        actual = found[key]
        if actual != expected:
            errors.append(
                f"{key[0]}: permitted workflow residue count {actual}, expected {expected}"
            )
    return errors


def violations(root: Path):
    """Return presentation-policy violations with bounded public allowances."""
    errors = []
    forbidden = (
        ("requirement identifier", re.compile(r"\b(?:FR|SC)-\d{3}\b")),
        ("task identifier", re.compile(r"\bT\d{3}\b")),
        ("obsolete helper", re.compile(
            r"\b(?:dev-install|dev-uninstall|dev-reload)\.sh\b|"
            r"tools/news-version\.py"
        )),
        ("stale contributor URL", re.compile(
            r"github\.com/matteob/xfce4-meowmenu-plugin"
        )),
        ("stale current tracker", re.compile(
            r"gitlab\.xfce\.org/[^\s)]*xfce4-meowmenu-plugin"
        )),
        ("retired coexistence gate", re.compile(
            r"whisker-overlap-check|whisker-overlap\.md"
        )),
    )
    method_terms = re.compile(r"Spec-" + r"Kit|spec-" + r"driven|\b(?:Codex|Claude)\b")

    for relative, path in repository_files(root):
        if relative in SELF_EXCLUDES:
            continue
        content = path.read_text(encoding="utf-8", errors="replace")
        for label, expression in forbidden:
            for match in expression.finditer(content):
                line = content.count("\n", 0, match.start()) + 1
                errors.append(f"{relative}:{line}: {label}: {match.group(0)}")
        for match in method_terms.finditer(content):
            line = content.count("\n", 0, match.start()) + 1
            errors.append(f"{relative}:{line}: internal methodology: {match.group(0)}")
        if misplaced_disclosure(relative, content):
            errors.append(f"{relative}: assistance disclosure is not allowed here")
        errors.extend(localization_claim_violations(relative, content))

    errors.extend(workflow_reference_violations(root))
    errors.extend(current_state_violations(root))

    for package_file in (
        "debian/control",
        "dist/rpm/xfce4-meowmenu-plugin.spec",
        "dist/arch/PKGBUILD",
        "data/metainfo/io.github.matteobonanomi.xfce4-meowmenu-plugin.metainfo.xml",
    ):
        content = (root / package_file).read_text(encoding="utf-8")
        if "Built for Xubuntu" in content:
            errors.append(f"{package_file}: permanent description is distro-specific")
    return errors


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path.cwd())
    args = parser.parse_args()
    errors = violations(args.root)
    if errors:
        raise SystemExit("\n".join(errors))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
