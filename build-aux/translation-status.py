#!/usr/bin/env python3
"""Generate the public translation status from the current POT intersection."""

import argparse
import ast
import os
import re
import subprocess
from pathlib import Path
from typing import NamedTuple


EXPECTED_LOCALES = (
    "am", "ar", "ast", "be", "bg", "ca", "ca@valencia", "cs", "cy",
    "da", "de", "el", "en_GB", "eo", "es", "et", "eu", "fa", "fi",
    "fr", "gl", "he", "hr", "hu", "id", "ie", "is", "it", "ja",
    "ka", "kk", "ko", "lt", "lv", "ms", "nb", "ne", "nl", "oc",
    "pl", "pt", "pt_BR", "ro", "ru", "sk", "sl", "sr", "sr@latin",
    "sv", "th", "tr", "uk", "uz", "vi", "zh_CN", "zh_TW",
)

# This map is deliberately explicit. A locale is not marked reviewed because
# it has a high percentage or a technically valid catalog.
FLUENT_REVIEW = {
    "de": "Users",
    "es": "Users",
    "fr": "Users",
    "en_GB": "Maintainer",
    "it": "Maintainer",
}

STAT_RE = {
    "translated": re.compile(r"(\d+) translated message"),
    "review_needed": re.compile(r"(\d+) fuzzy translation"),
    "untranslated": re.compile(r"(\d+) untranslated message"),
}
BEGIN_MARKER = "<!-- BEGIN GENERATED TRANSLATION STATUS -->"
END_MARKER = "<!-- END GENERATED TRANSLATION STATUS -->"
BASE_DOCUMENT = """---
layout: default
title: Translations
nav_order: 8
---

# Translation status

MeowMenu checks each catalog with gettext. Missing translations fall back
to English. Review records who checked the wording for that exact locale.

- **Not reviewed** means no human review has been recorded.
- **Users** means native speakers who use MeowMenu checked the translation.
- **Maintainer** means I reviewed the wording during development.

Later edits can change coverage. Review labels persist until the maintainer
updates them explicitly and apply only to the listed locale.

To improve a language, edit `po/<locale>.po`, run
`msgfmt --check --check-format -o /dev/null po/<locale>.po`, then
[open a pull request](https://github.com/matteobonanomi/xfce4-meowmenu-plugin/pulls).
"""


class CatalogError(RuntimeError):
    """Raised when a catalog cannot be checked or reconciled."""


FIELD = re.compile(r'(msgctxt|msgid_plural|msgid|msgstr(?:\[(\d+)\])?)\s+(".*")')
PLURAL_COUNT = re.compile(r"(?:^|;)\s*nplurals\s*=\s*([1-9]\d*)\s*;")
SOURCE_EQUIVALENT = re.compile(r"^#\s+Source-equivalent:\s*(.*)$")


class PoEntry(NamedTuple):
    values: dict
    flags: frozenset
    source_equivalent_reasons: tuple

    @property
    def source_equivalent_reason(self):
        if len(self.source_equivalent_reasons) == 1:
            return self.source_equivalent_reasons[0]
        return ""


class PoCatalog(NamedTuple):
    entries: dict
    nplurals: int


def po_blocks(path):
    """Yield entry lines with their own comments, even without blank separators."""
    lines = []
    complete = False
    obsolete = False
    for raw in Path(path).read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        starts_identity = line.startswith(("msgctxt ", "msgid "))
        starts_comment = line.startswith("#") and not line.startswith("#~")
        if (not line or (complete and (starts_identity or line.startswith("#")))
                or (obsolete and (starts_identity or starts_comment))):
            if lines:
                yield lines
            lines = []
            complete = False
            obsolete = False
        if line:
            lines.append(line)
            complete |= line.startswith(("msgstr ", "msgstr["))
            obsolete |= line.startswith("#~")
    if lines:
        yield lines


def read_catalog(path):
    """Read active gettext entries keyed by context, singular and plural.

    The gettext header is metadata and never becomes a message identity.
    """
    entries = {}
    nplurals = 0
    for lines in po_blocks(path):
        fields = {}
        values = {}
        flags = set()
        reasons = []
        fragments = None
        for line in lines:
            match = FIELD.fullmatch(line)
            try:
                if match:
                    name, index, quoted = match.groups()
                    fragments = [ast.literal_eval(quoted)]
                    if name.startswith("msgstr"):
                        values[int(index) if index is not None else None] = fragments
                    else:
                        fields[name] = fragments
                elif fragments is not None and line.startswith('"'):
                    fragments.append(ast.literal_eval(line))
            except (SyntaxError, ValueError) as error:
                raise CatalogError(f"{path}: invalid PO string {line!r}") from error
            if line.startswith("#,"):
                flags.update(flag.strip() for flag in line[2:].split(","))
            marker = SOURCE_EQUIVALENT.fullmatch(line)
            if marker:
                reasons.append(marker[1].strip())
        if "msgid" not in fields:
            continue
        context, msgid, plural = (
            "".join(fields[name]) if name in fields else None
            for name in ("msgctxt", "msgid", "msgid_plural")
        )
        values = {index: "".join(value) for index, value in values.items()}
        if msgid == "" and context is None:
            header = next(
                (line.partition(":")[2] for line in values.get(None, "").splitlines()
                 if line.startswith("Plural-Forms:")),
                "",
            )
            count = PLURAL_COUNT.search(header)
            nplurals = int(count[1]) if count else 0
            continue
        identity = (context, msgid, plural)
        if identity in entries:
            raise CatalogError(f"{path}: duplicate identity {identity!r}")
        entries[identity] = PoEntry(values, frozenset(flags), tuple(reasons))
    return PoCatalog(entries, nplurals)


def checked_catalog(path):
    """Check gettext syntax and format, including indices on empty plurals."""
    _run(["msgfmt", "--check", "--check-format", "-o", os.devnull, str(path)])
    catalog = read_catalog(path)
    if not any(identity[2] is not None for identity in catalog.entries):
        return catalog
    if not catalog.nplurals:
        raise CatalogError(f"{path}: plural identities require a valid nplurals header")
    required = set(range(catalog.nplurals))
    for identity, entry in catalog.entries.items():
        if identity[2] is not None and entry.values.keys() != required:
            raise CatalogError(f"{path}: incorrect plural indices for {identity!r}")
    return catalog


def catalog_states(identities, catalog, *, pre_marker=False):
    """Classify each source identity by completeness and translator intent.

    The pre-marker count retains unmarked copies only to measure the baseline
    from which existing source-equivalent decisions are migrated.
    """
    states = {}
    for identity in identities:
        _, msgid, plural = identity
        entry = catalog.entries.get(identity)
        if entry is None:
            states[identity] = "absent"
            continue
        if "fuzzy" in entry.flags:
            states[identity] = "review-needed"
            continue
        if plural is None:
            values = [entry.values.get(None)]
        else:
            values = [entry.values.get(index) for index in range(catalog.nplurals)]
        if not values or not all(values):
            states[identity] = "untranslated"
        elif all(value in (msgid, plural) for value in values):
            if entry.source_equivalent_reason:
                states[identity] = "accepted-source-equivalent"
            else:
                states[identity] = "accepted-equal-unmarked" if pre_marker else "review-needed"
        else:
            states[identity] = "accepted-localized"
    return states


def coverage_percent(accepted, total):
    """Round accepted coverage to the nearest whole percent, halves upward."""
    return (200 * accepted + total) // (2 * total) if total else 0


def _run(command, input_text=None):
    environment = dict(os.environ)
    environment["LC_ALL"] = "C"
    result = subprocess.run(
        command,
        check=False,
        input=input_text,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        env=environment,
    )
    if result.returncode:
        detail = (result.stderr or result.stdout).strip()
        raise CatalogError(f"{' '.join(command)}: {detail}")
    # gettext writes catalog data to stdout and diagnostics/statistics to
    # stderr. Keeping those streams separate prevents a warning from being
    # fed back into msgfmt when msgcomm produces an intersection.
    return result.stdout if result.stdout else result.stderr


def _parse_statistics(output):
    return {
        key: int(expression.search(output).group(1))
        if expression.search(output) else 0
        for key, expression in STAT_RE.items()
    }


def _msgfmt_statistics(catalog):
    output = _run([
        "msgfmt", "--check", "--check-format", "--statistics",
        "-o", os.devnull, str(catalog),
    ])
    return _parse_statistics(output)


def catalog_statistics(catalog, pot=None):
    """Return current translated, fuzzy, and empty counts for one catalog."""
    catalog = Path(catalog)
    if pot is None:
        return _msgfmt_statistics(catalog)

    # The POT is untranslated, so msgcomm retains the catalog state for the
    # common identity set while excluding retired catalog-only entries.
    _msgfmt_statistics(catalog)
    common = _run([
        "msgcomm", "--more-than=1", str(catalog), str(pot),
    ])
    return _parse_statistics(_run([
        "msgfmt", "--check", "--check-format", "--statistics",
        "-o", os.devnull, "-",
    ], input_text=common))


def validate_locale_set(root):
    """Return diagnostics for the fixed locale list and catalog filenames."""
    root = Path(root)
    po_dir = root / "po"
    declared = tuple(po_dir.joinpath("LINGUAS").read_text(encoding="utf-8").split())
    catalogs = tuple(sorted(path.stem for path in po_dir.glob("*.po")))
    errors = []
    if set(declared) != set(EXPECTED_LOCALES) or len(declared) != len(EXPECTED_LOCALES):
        errors.append("po/LINGUAS does not contain the fixed 56-locale set")
    if set(catalogs) != set(EXPECTED_LOCALES):
        errors.append("po/*.po does not match the fixed 56-locale set")
    if tuple(declared) != tuple(locale for locale in EXPECTED_LOCALES if locale in declared):
        errors.append("po/LINGUAS order contains duplicate or unexpected entries")
    return errors


def inventory(root):
    """Return one reconciled status record for every supported locale."""
    root = Path(root)
    errors = validate_locale_set(root)
    if errors:
        raise CatalogError("; ".join(errors))
    po_dir = root / "po"
    pot = po_dir / "xfce4-meowmenu-plugin.pot"
    _run(["msgfmt", "--check", "--check-format", "-o", os.devnull, str(pot)])
    identities = tuple(read_catalog(pot).entries)
    pot_total = len(identities)
    records = []
    for locale in EXPECTED_LOCALES:
        catalog = checked_catalog(po_dir / f"{locale}.po")
        states = catalog_states(identities, catalog)
        accepted = sum(state in {"accepted-localized", "accepted-source-equivalent"}
                       for state in states.values())
        review_needed = sum(state == "review-needed" for state in states.values())
        untranslated = sum(state == "untranslated" for state in states.values())
        absent = sum(state == "absent" for state in states.values())
        if accepted + review_needed + untranslated + absent != pot_total:
            raise CatalogError(f"{locale}: catalog states do not match POT inventory")
        records.append({
            "locale": locale,
            "technical": "Pass",
            "accepted": accepted,
            "review_needed": review_needed,
            "untranslated": untranslated,
            "absent": absent,
            "coverage": coverage_percent(accepted, pot_total),
            "fluent_review": FLUENT_REVIEW.get(locale, "Not reviewed"),
            "inventory_total": pot_total,
        })
    return records


def generated_section(records):
    """Render only the deterministic status block."""
    if not records:
        raise ValueError("translation status requires at least one locale")
    total = records[0]["inventory_total"]
    rows = [
        BEGIN_MARKER,
        "",
        f"The current inventory of {total} message identities is the denominator.",
        "Accepted counts complete, non-fuzzy localized wording and source "
        "wording kept with exactly one locale-specific `Source-equivalent:` "
        "comment. Equal source wording without that decision stays "
        "review-needed. Fuzzy values are review-needed; empty or partial values "
        "and absent identities earn no credit. Retired catalog entries are "
        "excluded. Coverage is accepted divided by the current inventory, "
        "rounded to the nearest whole percent with exact halves upward. Empty "
        "or missing values display the source English fallback. Technical "
        "validity and accepted coverage do not establish fluent review.",
        "",
        "Coverage shows the percentage of current interface messages with an accepted translation. Even 100% coverage can include mistakes. Review tells you who has checked the wording.",
        "",
        "| Locale | Coverage | Review |",
        "|---|---:|---|",
    ]
    rows.extend(
        f"| `{record['locale']}` | {record['coverage']}% | {record['fluent_review']} |"
        for record in records
    )
    rows.extend(["", END_MARKER])
    return "\n".join(rows)


def update_document(existing, records):
    """Replace only the generated section, preserving surrounding guidance."""
    section = generated_section(records)
    if BEGIN_MARKER in existing and END_MARKER in existing:
        pattern = re.compile(
            re.escape(BEGIN_MARKER) + r".*?" + re.escape(END_MARKER),
            re.DOTALL,
        )
        return pattern.sub(section, existing, count=1).rstrip() + "\n"

    lines = existing.splitlines()
    table_start = next(
        (index for index, line in enumerate(lines) if line.startswith("| Locale |")),
        None,
    )
    if table_start is not None:
        table_end = table_start
        while table_end < len(lines) and lines[table_end].startswith("|"):
            table_end += 1
        prefix = "\n".join(lines[:table_start]).rstrip()
        suffix = "\n".join(lines[table_end:]).lstrip()
        combined = prefix + "\n\n" + section
        if suffix:
            combined += "\n\n" + suffix
        return combined.rstrip() + "\n"
    return existing.rstrip() + "\n\n" + section + "\n"


def expected_document(root):
    """Return the document content that matches the current catalog inputs."""
    root = Path(root)
    path = root / "docs/translations.md"
    existing = path.read_text(encoding="utf-8") if path.is_file() else BASE_DOCUMENT
    return update_document(existing, inventory(root))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--output", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", action="store_true", help="write the generated section")
    mode.add_argument("--check", action="store_true", help="fail if the page is stale")
    args = parser.parse_args()

    output = args.output or args.root / "docs/translations.md"
    expected = expected_document(args.root)
    if args.check:
        if not output.is_file() or output.read_text(encoding="utf-8") != expected:
            raise SystemExit(f"{output} is out of date")
    else:
        output.write_text(expected, encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
