#!/usr/bin/env python3
"""Run the maintainer-facing localization inventory and catalog audit."""

import argparse
import csv
import hashlib
import importlib.util
import json
import os
import re
import subprocess
import tempfile
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
STATUS_SPEC = importlib.util.spec_from_file_location(
    "translation_status", ROOT / "build-aux" / "translation-status.py"
)
STATUS = importlib.util.module_from_spec(STATUS_SPEC)
STATUS_SPEC.loader.exec_module(STATUS)


# This is the known message-bearing source inventory. It is intentionally
# independent of the mutable POTFILES file so omissions remain detectable.
KNOWN_MESSAGE_SOURCES = (
    "panel-plugin/launcher/applications-page.cpp",
    "panel-plugin/launcher/category.cpp",
    "panel-plugin/ui/command-edit.cpp",
    "panel-plugin/launcher/element.cpp",
    "panel-plugin/launcher/favorites-page.cpp",
    "panel-plugin/places/favourites-section.cpp",
    "panel-plugin/places/history-section.cpp",
    "panel-plugin/places/home-section.cpp",
    "panel-plugin/ui/icon-size.cpp",
    "panel-plugin/launcher/launcher.cpp",
    "panel-plugin/launcher/page.cpp",
    "panel-plugin/places/places-item.cpp",
    "panel-plugin/places/places-page.cpp",
    "panel-plugin/core/plugin.cpp",
    "panel-plugin/launcher/recent-page.cpp",
    "panel-plugin/search/run-action.cpp",
    "panel-plugin/search/search-action.cpp",
    "panel-plugin/search/search-page.cpp",
    "panel-plugin/search/calculator-result.cpp",
    "panel-plugin/settings-dialog.cpp",
    "panel-plugin/ui/properties/general.cpp",
    "panel-plugin/ui/properties/extras.cpp",
    "panel-plugin/ui/properties/places.cpp",
    "panel-plugin/ui/properties/results-view.cpp",
    "panel-plugin/ui/properties/search-bar.cpp",
    "panel-plugin/ui/properties/search-bar-aliases.cpp",
    "panel-plugin/ui/properties/search-bar-actions.cpp",
    "panel-plugin/ui/properties/sidebar.cpp",
    "panel-plugin/ui/properties/user-session.cpp",
    "panel-plugin/settings.cpp",
    "panel-plugin/settings-defaults.cpp",
    "panel-plugin/calculator/calculator-engine.cpp",
    "panel-plugin/core/window.cpp",
    "panel-plugin/core/window-pages.cpp",
    "panel-plugin/core/xfce4-popup-meowmenu.cpp",
    "panel-plugin/presets/preset-builtins.cpp",
    "panel-plugin/presets/preset-io.cpp",
    "panel-plugin/meowmenu.desktop.in",
    "data/metainfo/io.github.matteobonanomi.xfce4-meowmenu-plugin.metainfo.xml",
)

def _run(command, cwd=None, check=True):
    environment = dict(os.environ)
    environment["LC_ALL"] = "C"
    result = subprocess.run(
        command,
        cwd=cwd,
        check=False,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        env=environment,
    )
    if check and result.returncode:
        detail = (result.stderr or result.stdout).strip()
        raise RuntimeError(f"{' '.join(map(str, command))}: {detail}")
    return result


def po_identities(path):
    """Return gettext identities, excluding the header and obsolete blocks."""
    return set(STATUS.read_catalog(path).entries)


def potfiles(root):
    """Return nonempty POTFILES entries and diagnostics for missing files."""
    path = Path(root) / "po/POTFILES"
    entries = []
    errors = []
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        entries.append(line)
        if not (Path(root) / line).is_file():
            errors.append(f"po/POTFILES lists missing source: {line}")
    return entries, errors


def source_membership(root):
    """Check mutable POTFILES membership against the known source inventory."""
    entries, errors = potfiles(root)
    expected = set(KNOWN_MESSAGE_SOURCES)
    listed = set(entries)
    errors.extend(
        f"po/POTFILES omits known message-bearing source: {source}"
        for source in sorted(expected - listed)
    )
    errors.extend(
        f"po/POTFILES contains an unapproved or message-free source: {source}"
        for source in sorted(listed - expected)
    )
    return errors


def fresh_pot_identities(root):
    """Extract a temporary POT with the same gettext options as the build."""
    root = Path(root)
    with tempfile.NamedTemporaryFile(prefix="meowmenu-audit-", suffix=".pot") as temp:
        command = [
            "xgettext", "--from-code=UTF-8", "--add-comments",
            "--keyword=_", "--keyword=N_", "--keyword=C_:1c,2",
            "--keyword=NC_:1c,2", "--keyword=g_dcgettext:2",
            "--keyword=g_dngettext:2,3", "--keyword=g_dpgettext2:2c,3",
            "--flag=N_:1:pass-c-format", "--flag=C_:2:pass-c-format",
            "--flag=NC_:2:pass-c-format", "--flag=g_dngettext:2:pass-c-format",
            "--flag=g_strdup_printf:1:c-format", "--flag=g_string_printf:2:c-format",
            "--flag=g_string_append_printf:2:c-format", "--flag=g_error_new:3:c-format",
            "--flag=g_set_error:4:c-format", "--flag=g_markup_printf_escaped:1:c-format",
            "--flag=g_log:3:c-format", "--flag=g_print:1:c-format",
            "--flag=g_printerr:1:c-format", "--flag=g_printf:1:c-format",
            "--flag=g_fprintf:2:c-format", "--flag=g_sprintf:2:c-format",
            "--flag=g_snprintf:3:c-format", "--directory", str(root),
            "--files-from", str(root / "po/POTFILES"), "--output", temp.name,
        ]
        result = _run(command, cwd=root, check=False)
        if result.returncode:
            raise RuntimeError(result.stderr.strip())
        return po_identities(temp.name)


def inventory_diagnostics(root):
    """Detect semantic drift between fresh extraction and the committed POT."""
    root = Path(root)
    committed = po_identities(root / "po/xfce4-meowmenu-plugin.pot")
    fresh = fresh_pot_identities(root)
    errors = []
    for identity in sorted(fresh - committed, key=str):
        errors.append(f"POT is missing freshly extracted identity: {identity[1]}")
    for identity in sorted(committed - fresh, key=str):
        errors.append(f"POT contains stale identity: {identity[1]}")
    return errors


def catalog_diagnostics(root):
    """Check catalog syntax, debris, retired identities, and unresolved fuzzy entries."""
    root = Path(root)
    pot = root / "po/xfce4-meowmenu-plugin.pot"
    current = po_identities(pot)
    errors = []
    for locale in STATUS.EXPECTED_LOCALES:
        path = root / "po" / f"{locale}.po"
        if not path.is_file():
            errors.append(f"missing catalog: {path.relative_to(root)}")
            continue
        try:
            catalog = STATUS.checked_catalog(path)
        except STATUS.CatalogError as error:
            errors.append(str(error))
            continue
        retired = catalog.entries.keys() - current
        errors.extend(
            f"{locale}: retired active identity: {identity[1]}"
            for identity in sorted(retired, key=str)
        )
        content = path.read_text(encoding="utf-8")
        if re.search(r"^#~ msgid ", content, re.MULTILINE):
            errors.append(f"{locale}: obsolete catalog entries remain")
        if re.search(r"^#\| msgid ", content, re.MULTILINE):
            errors.append(f"{locale}: previous-source blocks remain")
        errors.extend(
            f"{locale}: unresolved fuzzy identity: {identity!r}"
            for identity, entry in catalog.entries.items()
            if "fuzzy" in entry.flags
        )
    return errors


REVIEW_FIELDS = (
    "locale", "context", "msgid", "plural", "baseline_scope", "baseline_state",
    "candidate_origin", "technical_check", "context_check", "terminology_check",
    "confidence", "disposition", "justification",
)
SUMMARY_FIELDS = (
    "locale", "inventory_total", "baseline_accepted", "baseline_gaps",
    "final_accepted", "final_review_needed", "final_untranslated", "final_absent",
    "accepted_delta", "no_increase_reason", "fluent_review",
)
BASELINE_FIELDS = REVIEW_FIELDS[:6]
SUMMARY_BASELINE_FIELDS = SUMMARY_FIELDS[:4]
ACCEPTED_STATES = {"accepted-localized", "accepted-source-equivalent"}
CHECK_FIELDS = ("technical_check", "context_check", "terminology_check")
DISPOSITION_STATES = {
    "localized": {"accepted-localized"},
    "source-equivalent": {"accepted-source-equivalent"},
    "fallback": {"untranslated", "absent"},
}


def fingerprint(data):
    return hashlib.sha256(data).hexdigest()


def baseline_path(ledger):
    return ledger.with_name(ledger.name + ".baseline.json")


def row_values(row, fields):
    return tuple(str(row[field]) for field in fields)


def identity_key(identity):
    return tuple(field if field is not None else "" for field in identity)


def snapshot_payload(snapshot):
    return json.dumps(snapshot, ensure_ascii=False, sort_keys=True, indent=2) + "\n"


def read_evidence_csv(path, fields):
    """Read an exact evidence schema and reject missing or extra cells."""
    with path.open(encoding="utf-8", newline="") as stream:
        reader = csv.DictReader(stream, strict=True)
        if tuple(reader.fieldnames or ()) != fields:
            raise ValueError(f"{path}: unexpected CSV header")
        rows = list(reader)
        for number, row in enumerate(rows, start=2):
            if None in row or None in row.values():
                raise ValueError(f"{path}:{number}: wrong number of CSV fields")
    return rows


def summary_values(locale, states, prior_accepted):
    """Derive summary fields from strict counts and explicit review evidence."""
    counts = {
        "final_accepted": sum(state in ACCEPTED_STATES for state in states.values()),
        "final_review_needed": sum(state == "review-needed" for state in states.values()),
        "final_untranslated": sum(state == "untranslated" for state in states.values()),
        "final_absent": sum(state == "absent" for state in states.values()),
    }
    counts["accepted_delta"] = counts["final_accepted"] - prior_accepted
    counts["fluent_review"] = STATUS.FLUENT_REVIEW.get(locale, "Not reviewed")
    return counts


def initialize_review(root, ledger, summary):
    """Freeze original POT/PO fingerprints, target identities and locale counts.

    Keep the frozen fields beside the editable evidence so removing a review
    row or changing its baseline cannot silently shrink the assessment scope.
    """
    ledger, summary = Path(ledger), Path(summary)
    snapshot = baseline_path(ledger)
    paths = (ledger, summary, snapshot)
    if len({path.resolve() for path in paths}) != len(paths):
        raise ValueError("review ledger, locale summary and baseline must use distinct paths")
    for path in paths:
        if os.path.lexists(path):
            raise ValueError(f"baseline output already exists: {path}")

    errors = STATUS.validate_locale_set(root)
    if errors:
        raise ValueError("\n".join(errors))
    po = Path(root) / "po"
    pot = po / "xfce4-meowmenu-plugin.pot"
    pot_fingerprint = fingerprint(pot.read_bytes())
    identities = STATUS.read_catalog(pot).entries
    if len({identity_key(identity) for identity in identities}) != len(identities):
        raise ValueError("POT identities cannot be distinguished in evidence CSV")
    review_rows = []
    summary_rows = []
    catalogs = {}
    for locale in STATUS.EXPECTED_LOCALES:
        catalog_path = po / f"{locale}.po"
        catalogs[locale] = fingerprint(catalog_path.read_bytes())
        catalog = STATUS.checked_catalog(catalog_path)
        states = STATUS.catalog_states(identities, catalog, pre_marker=True)
        accepted = sum(state.startswith("accepted-") for state in states.values())
        for identity, state in states.items():
            if state in ACCEPTED_STATES:
                continue
            scope = "equal-value-migration" if state == "accepted-equal-unmarked" else "gap"
            review_rows.append(dict(zip(
                BASELINE_FIELDS, (locale, *identity_key(identity), scope, state)
            )))
        strict_states = STATUS.catalog_states(identities, catalog)
        summary_rows.append({
            "locale": locale,
            "inventory_total": len(identities),
            "baseline_accepted": accepted,
            "baseline_gaps": len(identities) - accepted,
            **summary_values(locale, strict_states, accepted),
        })

    if pot_fingerprint != fingerprint(pot.read_bytes()) or any(
        digest != fingerprint((po / f"{locale}.po").read_bytes())
        for locale, digest in catalogs.items()
    ):
        raise ValueError("POT or catalogs changed during baseline capture")
    frozen = {
        "pot_fingerprint": pot_fingerprint,
        "catalog_fingerprints": catalogs,
        "targets": [row_values(row, BASELINE_FIELDS) for row in review_rows],
        "locales": [row_values(row, SUMMARY_BASELINE_FIELDS) for row in summary_rows],
    }
    sealed = {"baseline": frozen, "fingerprint": fingerprint(snapshot_payload(frozen).encode())}

    # Create exclusively and undo files created by this invocation upon failure.
    created = []
    try:
        for path, fields, rows in (
            (ledger, REVIEW_FIELDS, review_rows),
            (summary, SUMMARY_FIELDS, summary_rows),
        ):
            with path.open("x", encoding="utf-8", newline="") as stream:
                created.append(path)
                writer = csv.DictWriter(stream, fieldnames=fields)
                writer.writeheader()
                writer.writerows(rows)
        with snapshot.open("x", encoding="utf-8") as stream:
            created.append(snapshot)
            stream.write(snapshot_payload(sealed))
    except OSError:
        for path in created:
            path.unlink()
        raise
    return len(review_rows), len(summary_rows)


def read_baseline(ledger, pot):
    """Verify the captured scope against its stored fingerprint."""
    path = baseline_path(ledger)
    with path.open(encoding="utf-8") as stream:
        sealed = json.load(stream)
    try:
        frozen = sealed["baseline"]
        valid = sealed["fingerprint"] == fingerprint(snapshot_payload(frozen).encode())
        pot_matches = frozen["pot_fingerprint"] == fingerprint(pot.read_bytes())
        catalogs_match = set(frozen["catalog_fingerprints"]) == set(STATUS.EXPECTED_LOCALES)
        targets = {tuple(row[:4]): tuple(row) for row in frozen["targets"]}
        summaries = {row[0]: tuple(row) for row in frozen["locales"]}
        valid = valid and catalogs_match and len(targets) == len(frozen["targets"])
        valid = valid and tuple(summaries) == STATUS.EXPECTED_LOCALES
    except (KeyError, TypeError, IndexError) as error:
        raise ValueError(f"{path}: malformed baseline") from error
    if not valid:
        raise ValueError(f"{path}: changed baseline fingerprint or locale set")
    if not pot_matches:
        raise ValueError(f"{path}: changed POT fingerprint")
    return targets, summaries


def review_error(row, state, entry):
    """Reconcile a final disposition with the current catalog and its checks."""
    disposition = row["disposition"]
    if not disposition:
        return "unfinished review disposition"
    if disposition not in DISPOSITION_STATES:
        return f"unknown disposition {disposition!r}"
    if row["candidate_origin"] not in {"inherited", "contributor", "machine-assisted", "none"}:
        return "unknown candidate origin"
    confidence = row["confidence"]
    if confidence not in {"optimal", "non-ambiguous", "low-confidence", "n-a"}:
        return "unknown confidence"
    checks = {row[field] for field in CHECK_FIELDS}
    if not checks <= {"pass", "fail", "n-a"}:
        return "unknown review check result"
    if disposition != "fallback":
        if checks != {"pass"}:
            return "accepted wording checks must pass"
        if row["candidate_origin"] == "none":
            return "accepted wording requires a candidate"
        if confidence == "low-confidence" or (
            row["candidate_origin"] == "machine-assisted" and confidence == "n-a"
        ):
            return "accepted wording has low confidence or lacks a confidence judgment"
    if state not in DISPOSITION_STATES[disposition]:
        return f"{disposition} disposition conflicts with catalog state {state}"
    if disposition == "source-equivalent" and (
        " ".join(entry.source_equivalent_reason.split()) != " ".join(row["justification"].split())
    ):
        return "source-equivalent marker reason does not match review justification"
    return ""


def ledger_diagnostics(root, ledger, summary, *, locale=None):
    """Validate frozen scope globally and final decisions for the selected locales."""
    ledger, summary = Path(ledger), Path(summary)
    po = Path(root) / "po"
    pot = po / "xfce4-meowmenu-plugin.pot"
    try:
        targets, baseline_summaries = read_baseline(ledger, pot)
        review_rows = read_evidence_csv(ledger, REVIEW_FIELDS)
        summaries = read_evidence_csv(summary, SUMMARY_FIELDS)
        identities = {
            identity_key(identity): identity for identity in STATUS.read_catalog(pot).entries
        }
    except (OSError, ValueError, csv.Error, STATUS.CatalogError) as error:
        return [str(error)]

    errors = []
    review_by_locale = {name: [] for name in STATUS.EXPECTED_LOCALES}
    seen = set()
    for row in review_rows:
        key = row_values(row, REVIEW_FIELDS[:4])
        name, *identity_fields = key
        if key in seen:
            errors.append(f"{key!r}: duplicate review identity")
        elif key not in targets or tuple(identity_fields) not in identities:
            errors.append(f"{key!r}: unknown baseline target")
        elif row_values(row, BASELINE_FIELDS) != targets[key]:
            errors.append(f"{key!r}: changed baseline fields")
        else:
            review_by_locale[name].append((identities[tuple(identity_fields)], row))
        seen.add(key)
    errors.extend(f"{key!r}: missing baseline target" for key in targets.keys() - seen)

    if tuple(row["locale"] for row in summaries) != STATUS.EXPECTED_LOCALES:
        errors.append("locale summary must contain every supported locale once in order")
        return errors
    for row in summaries:
        name = row["locale"]
        baseline = baseline_summaries[name]
        if row_values(row, SUMMARY_BASELINE_FIELDS) != baseline:
            errors.append(f"{name}: changed baseline summary fields")
            continue
        if locale is not None and locale != name:
            continue
        errors.extend(locale_review_diagnostics(po, row, review_by_locale[name], identities.values()))
    return errors


def locale_review_diagnostics(po, summary, review, identities):
    """Compare final locale values, decisions and derived counts with the evidence."""
    locale = summary["locale"]
    try:
        catalog = STATUS.checked_catalog(po / f"{locale}.po")
    except (OSError, STATUS.CatalogError) as error:
        return [str(error)]
    states = STATUS.catalog_states(identities, catalog)
    errors = []
    for identity, row in review:
        detail = review_error(row, states[identity], catalog.entries.get(identity))
        if detail:
            errors.append(f"{locale} {identity!r}: {detail}")
    expected = summary_values(locale, states, int(summary["baseline_accepted"]))
    for field, value in expected.items():
        if summary[field] != str(value):
            errors.append(f"{locale}: {field} must be {value!r} for the current catalog")
    delta = expected["accepted_delta"]
    if delta < 0:
        errors.append(f"{locale}: accepted coverage decreased by {-delta} messages")
    elif delta == 0 and int(summary["baseline_gaps"]) and not summary["no_increase_reason"].strip():
        errors.append(f"{locale}: missing reason for unchanged accepted coverage")
    return errors


def status_diagnostics(root):
    """Detect stale or manually altered generated status documentation."""
    root = Path(root)
    try:
        expected = STATUS.expected_document(root)
    except (OSError, STATUS.CatalogError) as error:
        return [f"status generation failed: {error}"]
    path = root / "docs/translations.md"
    if not path.is_file() or path.read_text(encoding="utf-8") != expected:
        return ["docs/translations.md is stale or manually altered"]
    return []


def all_diagnostics(root):
    """Run all automatic checks; the visible-surface review remains manual."""
    errors = []
    errors.extend(source_membership(root))
    errors.extend(inventory_diagnostics(root))
    errors.extend(STATUS.validate_locale_set(root))
    errors.extend(catalog_diagnostics(root))
    errors.extend(status_diagnostics(root))
    return errors


def _fixture_catalog(language="xx", translated=True):
    value = "Known" if translated else ""
    return (
        'msgid ""\nmsgstr ""\n'
        f'"Language: {language}\\n"\n'
        '"Plural-Forms: nplurals=2; plural=(n != 1);\\n"\n\n'
        'msgid "known"\n'
        f'msgstr "{value}"\n'
    )


def run_self_test():
    """Exercise deliberate mutations in an isolated temporary repository."""
    with tempfile.TemporaryDirectory(prefix="meowmenu-localization-audit-") as temporary:
        root = Path(temporary)
        (root / "po").mkdir()
        (root / "data/metainfo").mkdir(parents=True)
        (root / "docs").mkdir()
        files = list(KNOWN_MESSAGE_SOURCES)
        for relative in files:
            path = root / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('', encoding='utf-8')
        first_source = root / KNOWN_MESSAGE_SOURCES[0]
        first_source.write_text('const char* label = _("known");\n', encoding='utf-8')
        (root / "po/POTFILES").write_text("\n".join(files) + "\n", encoding="utf-8")
        (root / "po/xfce4-meowmenu-plugin.pot").write_text(
            'msgid ""\nmsgstr ""\n"Language: C\\n"\n\nmsgid "known"\nmsgstr ""\n',
            encoding='utf-8',
        )
        (root / "po/LINGUAS").write_text("\n".join(STATUS.EXPECTED_LOCALES) + "\n", encoding='utf-8')
        for locale in STATUS.EXPECTED_LOCALES:
            (root / "po" / f"{locale}.po").write_text(
                _fixture_catalog(locale), encoding='utf-8'
            )
        records = STATUS.inventory(root)
        (root / "docs/translations.md").write_text(
            STATUS.update_document("# Status\n", records), encoding='utf-8'
        )
        assert not all_diagnostics(root)

        potfiles = (root / "po/POTFILES").read_text(encoding='utf-8')
        (root / "po/POTFILES").write_text(
            potfiles.replace(files[0] + "\n", "", 1), encoding='utf-8'
        )
        assert source_membership(root)
        (root / "po/POTFILES").write_text(potfiles, encoding='utf-8')

        (root / "po/xfce4-meowmenu-plugin.pot").write_text(
            'msgid ""\nmsgstr ""\n"Language: C\\n"\n\nmsgid "different"\nmsgstr ""\n',
            encoding='utf-8',
        )
        assert inventory_diagnostics(root)
        (root / "po/xfce4-meowmenu-plugin.pot").write_text(
            'msgid ""\nmsgstr ""\n"Language: C\\n"\n\nmsgid "known"\nmsgstr ""\n',
            encoding='utf-8',
        )

        linguas = (root / "po/LINGUAS").read_text(encoding='utf-8')
        (root / "po/LINGUAS").write_text(linguas.replace("am\n", "", 1), encoding='utf-8')
        assert STATUS.validate_locale_set(root)
        (root / "po/LINGUAS").write_text(linguas, encoding='utf-8')

        catalog = root / "po/am.po"
        catalog.write_text(catalog.read_text(encoding='utf-8') + '\n#~ msgid "retired"\n#~ msgstr "old"\n', encoding='utf-8')
        assert catalog_diagnostics(root)
        catalog.write_text(_fixture_catalog("am"), encoding='utf-8')

        docs = root / "docs/translations.md"
        original = docs.read_text(encoding='utf-8')
        stale = original.replace("| `am` |", "| `missing` |", 1)
        assert stale != original
        docs.write_text(stale, encoding='utf-8')
        assert status_diagnostics(root)
        docs.write_text(STATUS.update_document("# Status\n", STATUS.inventory(root)), encoding='utf-8')

        invalid = root / "po/invalid.po"
        invalid.write_text(
            'msgid ""\nmsgstr ""\n"Language: xx\\n"\n\n'
            '#, c-format\nmsgid "Value: %s"\nmsgstr "Value"\n',
            encoding='utf-8',
        )
        try:
            STATUS.catalog_statistics(invalid, root / "po/xfce4-meowmenu-plugin.pot")
        except STATUS.CatalogError:
            pass
        else:
            raise AssertionError("invalid placeholder was not detected")
        invalid.unlink()

        ledger, summary = root / "review.csv", root / "locales.csv"
        count, locales = initialize_review(root, ledger, summary)
        assert count == 0 and locales == len(STATUS.EXPECTED_LOCALES)
        assert not ledger_diagnostics(root, ledger, summary)
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, default=ROOT)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--self-test', action='store_true')
    mode.add_argument('--initialize-review-ledger', type=Path)
    mode.add_argument('--review-ledger', type=Path)
    parser.add_argument('--locale-summary', type=Path)
    parser.add_argument('--locale', choices=STATUS.EXPECTED_LOCALES,
                        help='validate final decisions for one locale')
    args = parser.parse_args()
    ledger = args.initialize_review_ledger or args.review_ledger
    if bool(ledger) != bool(args.locale_summary):
        parser.error('review ledger and locale summary must be supplied together')
    if args.locale and not args.review_ledger:
        parser.error('--locale requires --review-ledger')
    if args.self_test:
        run_self_test()
        print('localization audit self-test passed')
        return 0
    try:
        if args.initialize_review_ledger:
            count, locales = initialize_review(args.root, ledger, args.locale_summary)
            print(f'Frozen baseline contains {count} review targets across {locales} locales')
            return 0
        errors = [] if args.locale else all_diagnostics(args.root)
        if args.review_ledger:
            errors.extend(ledger_diagnostics(
                args.root, ledger, args.locale_summary, locale=args.locale
            ))
    except (OSError, ValueError, RuntimeError) as error:
        raise SystemExit(str(error)) from error
    if errors:
        raise SystemExit("\n".join(errors))
    print('localization audit passed; visible-surface review remains a maintainer check')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
