#!/usr/bin/env python3

import csv
import importlib.util
import re
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[1]
HELPER = ROOT / "build-aux" / "translation-status.py"
SPEC = importlib.util.spec_from_file_location("translation_status", HELPER)
STATUS = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(STATUS)
AUDIT_HELPER = ROOT / "build-aux" / "localization-audit.py"
AUDIT_SPEC = importlib.util.spec_from_file_location(
    "localization_audit", AUDIT_HELPER
)
AUDIT = importlib.util.module_from_spec(AUDIT_SPEC)
AUDIT_SPEC.loader.exec_module(AUDIT)


POT = '''msgid ""
msgstr ""
"Project-Id-Version: fixture\\n"
"Language: C\\n"

msgid "translated"
msgstr "Translated"

msgctxt "menu"
msgid "empty"
msgstr ""

msgid "fuzzy"
msgstr ""

msgid "items"
msgid_plural "items"
msgstr[0] ""
msgstr[1] ""
'''

CATALOG = '''msgid ""
msgstr ""
"Project-Id-Version: fixture\\n"
"Language: xx\\n"
"Plural-Forms: nplurals=2; plural=(n != 1);\\n"

msgid "translated"
msgstr "Translated"

msgctxt "menu"
msgid "empty"
msgstr ""

#, fuzzy
msgid "fuzzy"
msgstr "Old wording"

msgid "items"
msgid_plural "items"
msgstr[0] "one item"
msgstr[1] "many items"

msgid "retired"
msgstr "Retired"
'''


class TranslationStatusTest(unittest.TestCase):
    def write_fixture(self, directory, name, content):
        path = Path(directory) / name
        path.write_text(content, encoding="utf-8")
        return path

    def test_identity_states_and_translator_comments(self):
        content = CATALOG + '''

# Source-equivalent: This locale uses the command name verbatim.
msgctxt "command"
msgid "test"
msgstr "test"
msgctxt "label"
msgid "test"
msgstr "test"

#. Source-equivalent: Extracted comments do not record translator intent.
msgctxt "help"
msgid "test"
msgstr "test"

# Source-equivalent:
msgctxt "empty reason"
msgid "test"
msgstr "test"

# Source-equivalent: First reason.
# Source-equivalent: Second reason.
msgctxt "repeated reason"
msgid "test"
msgstr "test"

#, fuzzy
msgid "fuzzy empty"
msgstr ""

#~ msgid "obsolete"
#~ msgstr "obsolete"
'''
        with tempfile.TemporaryDirectory() as temporary:
            path = self.write_fixture(temporary, "xx.po", content)
            catalog = STATUS.checked_catalog(path)
        identities = [
            ("command", "test", None), ("label", "test", None),
            ("help", "test", None), ("empty reason", "test", None),
            ("repeated reason", "test", None), (None, "fuzzy empty", None),
            (None, "obsolete", None), (None, "translated", None),
            ("menu", "empty", None), (None, "items", "items"),
        ]
        states = STATUS.catalog_states(identities, catalog)
        self.assertEqual(list(states.values()), [
            "accepted-source-equivalent", "review-needed", "review-needed",
            "review-needed", "review-needed", "review-needed", "absent",
            "accepted-localized", "untranslated", "accepted-localized",
        ])
        baseline = STATUS.catalog_states(identities, catalog, pre_marker=True)
        self.assertEqual(baseline[("label", "test", None)], "accepted-equal-unmarked")
        self.assertEqual(baseline[(None, "fuzzy empty", None)], "review-needed")

    def test_plural_requires_all_forms_and_checks_indices(self):
        with tempfile.TemporaryDirectory() as temporary:
            identity = (None, "items", "items")
            partial = CATALOG.replace('msgstr[1] "many items"', 'msgstr[1] ""')
            path = self.write_fixture(temporary, "xx.po", partial)
            self.assertEqual(
                STATUS.catalog_states([identity], STATUS.checked_catalog(path))[identity],
                "untranslated",
            )
            for value in ("", 'msgstr[2] "many items"\n'):
                with self.subTest(value=value):
                    path.write_text(partial.replace('msgstr[1] ""\n', value),
                                    encoding="utf-8")
                    with self.assertRaises(STATUS.CatalogError):
                        STATUS.checked_catalog(path)

    def test_coverage_rounds_half_up(self):
        self.assertEqual(STATUS.coverage_percent(5, 201), 2)
        self.assertEqual(STATUS.coverage_percent(5, 200), 3)
        self.assertEqual(STATUS.coverage_percent(5, 199), 3)
        self.assertEqual(STATUS.coverage_percent(0, 0), 0)

    @staticmethod
    def rewrite_review_csv(path, rows):
        with path.open("w", encoding="utf-8", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=AUDIT.REVIEW_FIELDS)
            writer.writeheader()
            writer.writerows(rows)

    def test_baseline_and_disposition_validation(self):
        with tempfile.TemporaryDirectory() as temporary, patch.object(
            AUDIT.STATUS, "EXPECTED_LOCALES", ("xx",)
        ):
            root = Path(temporary)
            po = root / "po"
            po.mkdir()
            self.write_fixture(po, "LINGUAS", "xx\n")
            pot = self.write_fixture(po, "xfce4-meowmenu-plugin.pot", POT)
            catalog = self.write_fixture(
                po, "xx.po",
                CATALOG.replace('msgid "retired"\nmsgstr "Retired"\n', "")
                .replace('msgstr "Translated"', 'msgstr "translated"'),
            )
            ledger, summary = root / "review.csv", root / "locales.csv"
            AUDIT.initialize_review(root, ledger, summary)
            with self.assertRaisesRegex(ValueError, "already exists"):
                AUDIT.initialize_review(root, ledger, summary)
            with ledger.open(encoding="utf-8", newline="") as stream:
                rows = list(csv.DictReader(stream))
            self.assertEqual(len(rows), 3)
            self.assertTrue(any("unfinished" in error for error in
                                AUDIT.ledger_diagnostics(root, ledger, summary)))

            catalog.write_text(
                catalog.read_text(encoding="utf-8")
                .replace('#, fuzzy\nmsgid "fuzzy"\nmsgstr "Old wording"',
                         'msgid "fuzzy"\nmsgstr ""')
                .replace('msgid "translated"', '# Source-equivalent: Uses this label.\n'
                         'msgid "translated"')
                .replace('msgid "empty"\nmsgstr ""', 'msgid "empty"\nmsgstr "Empty"'),
                encoding="utf-8",
            )
            for row in rows:
                row.update(candidate_origin="machine-assisted", technical_check="pass",
                           context_check="pass", terminology_check="pass",
                           confidence="non-ambiguous", disposition="localized")
                if row["msgid"] == "translated":
                    row.update(disposition="source-equivalent", justification="Uses this label.")
                if row["msgid"] == "fuzzy":
                    row.update(disposition="fallback", confidence="low-confidence")
            self.rewrite_review_csv(ledger, rows)
            with summary.open(encoding="utf-8", newline="") as stream:
                summaries = list(csv.DictReader(stream))
            summaries[0].update(final_accepted=3, final_review_needed=0,
                                final_untranslated=1, accepted_delta=1)
            with summary.open("w", encoding="utf-8", newline="") as stream:
                writer = csv.DictWriter(stream, fieldnames=AUDIT.SUMMARY_FIELDS)
                writer.writeheader()
                writer.writerows(summaries)
            self.assertEqual(AUDIT.ledger_diagnostics(root, ledger, summary), [])
            self.assertEqual(AUDIT.ledger_diagnostics(root, ledger, summary, locale="xx"), [])

            for altered, expected in (
                (rows[:-1], "missing baseline target"),
                (rows + rows[:1], "duplicate review identity"),
                ([dict(rows[0], baseline_state="absent"), *rows[1:]], "changed baseline"),
                ([dict(rows[0], confidence="low-confidence"), *rows[1:]], "low confidence"),
                ([dict(rows[0], justification="An unrelated reason."), *rows[1:]],
                 "marker reason"),
                ([dict(rows[0], technical_check="fail"), *rows[1:]], "checks must pass"),
                ([dict(rows[0], disposition="localized"), *rows[1:]], "conflicts with catalog"),
            ):
                with self.subTest(expected=expected):
                    self.rewrite_review_csv(ledger, altered)
                    self.assertTrue(any(expected in error for error in
                                        AUDIT.ledger_diagnostics(root, ledger, summary)))
            self.rewrite_review_csv(ledger, rows)
            current = catalog.read_text(encoding="utf-8")
            catalog.write_text(
                current.replace('msgstr "Empty"', 'msgstr ""')
                .replace('msgstr[0] "one item"', 'msgstr[0] ""'),
                encoding="utf-8",
            )
            diagnostics = AUDIT.ledger_diagnostics(root, ledger, summary)
            self.assertTrue(any("accepted coverage decreased" in error for error in diagnostics))
            catalog.write_text(
                current.replace('msgstr "Empty"', 'msgstr ""'), encoding="utf-8"
            )
            diagnostics = AUDIT.ledger_diagnostics(root, ledger, summary)
            self.assertTrue(any("missing reason" in error for error in diagnostics))
            catalog.write_text(current, encoding="utf-8")
            pot.write_text(POT + '\nmsgid "new"\nmsgstr ""\n', encoding="utf-8")
            self.assertTrue(any("changed POT" in error for error in
                                AUDIT.ledger_diagnostics(root, ledger, summary)))

    def test_inventory_uses_current_identity_states_and_ignores_retired_entries(self):
        catalog_text = CATALOG.replace(
            '\nmsgctxt "menu"\nmsgid "empty"\nmsgstr ""\n', ""
        ).replace(
            '\nmsgid "items"\nmsgid_plural "items"\nmsgstr[0] "one item"\nmsgstr[1] "many items"\n',
            "",
        ) + '\n#~ msgid "obsolete"\n#~ msgstr "old wording"\n'
        with tempfile.TemporaryDirectory() as temporary, patch.object(
            STATUS, "EXPECTED_LOCALES", ("xx",)
        ):
            root = Path(temporary)
            po = root / "po"
            po.mkdir()
            self.write_fixture(po, "LINGUAS", "xx\n")
            self.write_fixture(po, "xfce4-meowmenu-plugin.pot", POT)
            self.write_fixture(po, "xx.po", catalog_text)
            record = STATUS.inventory(root)[0]
            self.assertEqual(record["inventory_total"], 4)
            self.assertEqual(record["accepted"], 1)
            self.assertEqual(record["review_needed"], 1)
            self.assertEqual(record["untranslated"], 0)
            self.assertEqual(record["absent"], 2)
            self.assertEqual(record["coverage"], 25)

    def test_malformed_catalog_is_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            catalog = self.write_fixture(
                temporary,
                "xx.po",
                'msgid "unterminated\nmsgstr "value"\n',
            )
            with self.assertRaises(STATUS.CatalogError):
                STATUS.checked_catalog(catalog)

    def test_generated_section_has_one_kpi_and_no_provenance(self):
        records = [{
            "locale": "xx",
            "technical": "Pass",
            "accepted": 1,
            "review_needed": 0,
            "untranslated": 1,
            "absent": 0,
            "coverage": 50,
            "fluent_review": "Not reviewed",
            "inventory_total": 2,
        }]
        section = STATUS.generated_section(records)
        prose = section.split("| Locale |", 1)[0]
        words = re.findall(r"\b[\w'-]+\b", prose)
        header = next(line for line in section.splitlines() if line.startswith("| Locale |"))
        self.assertLessEqual(len(words), 150)
        self.assertEqual(header.count("Coverage"), 1)
        self.assertIn("current inventory", prose)
        self.assertIn("denominator", prose)
        self.assertIn("localized wording", prose)
        self.assertIn("Source-equivalent:", prose)
        self.assertIn("Equal source wording without that decision", prose)
        self.assertIn("Fuzzy values are review-needed", prose)
        self.assertIn("empty or partial values", prose)
        self.assertIn("absent identities earn no credit", prose)
        self.assertIn("Retired catalog entries are excluded", prose)
        self.assertIn("exact halves upward", prose)
        self.assertIn("source English fallback", prose)
        self.assertIn("do not establish fluent review", prose)
        self.assertIn(
            "msgfmt --check --check-format -o /dev/null", STATUS.BASE_DOCUMENT
        )
        self.assertIn("Coverage shows the percentage of current interface messages with an accepted translation. Even 100% coverage can include mistakes. Review tells you who has checked the wording.\n\n| Locale | Coverage | Review |", section)
        self.assertIn("| `xx` | 50% | Not reviewed |", section)
        self.assertNotIn("Provenance", section)
        self.assertNotIn("machine-assisted", section)
        self.assertNotIn("candidate_origin", section)

    def test_document_update_preserves_surrounding_guidance(self):
        records = [{
            "locale": "xx",
            "technical": "Pass",
            "accepted": 2,
            "review_needed": 0,
            "untranslated": 0,
            "absent": 0,
            "coverage": 100,
            "fluent_review": "Not reviewed",
            "inventory_total": 2,
        }]
        existing = "# Translation status\n\nKeep this guidance.\n\n"
        updated = STATUS.update_document(existing, records)
        self.assertIn("Keep this guidance.", updated)
        self.assertIn(STATUS.BEGIN_MARKER, updated)
        self.assertIn(STATUS.END_MARKER, updated)

    def test_real_status_page_is_current(self):
        subprocess.run(
            [
                "python3",
                str(HELPER),
                "--root",
                str(ROOT),
                "--output",
                str(ROOT / "docs/translations.md"),
                "--check",
            ],
            check=True,
        )

    def test_catalog_rows_and_review_independence(self):
        records = STATUS.inventory(ROOT)
        locales = (ROOT / "po/LINGUAS").read_text().split()
        rows = STATUS.generated_section(records).splitlines()
        data = [row.split("|") for row in rows if row.startswith("| `")]
        self.assertCountEqual([row[1].strip(" `") for row in data], locales)
        for record in records:
            locale = record["locale"]
            expected = STATUS.FLUENT_REVIEW.get(locale, "Not reviewed")
            self.assertEqual(record["fluent_review"], expected)
        # A new interface message changes the denominator for every locale.
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            po = root / "po"
            po.mkdir()
            for source in (ROOT / "po").glob("*.po"):
                (po / source.name).symlink_to(source)
            (po / "LINGUAS").symlink_to(ROOT / "po/LINGUAS")
            template = next((ROOT / "po").glob("*.pot"))
            copy = po / template.name
            copy.write_text(template.read_text() + '\nmsgid "New fixture message"\nmsgstr ""\n')
            changed = STATUS.inventory(root)
            for before, after in zip(records, changed, strict=True):
                self.assertEqual(after["inventory_total"], before["inventory_total"] + 1)
                self.assertEqual(after["fluent_review"], before["fluent_review"])
            copy.write_text(template.read_text())
            self.assertEqual(STATUS.inventory(root), records)

        with patch.dict(STATUS.FLUENT_REVIEW, {"de": "Maintainer"}):
            updated = STATUS.inventory(ROOT)
        for record in records:
            if record["locale"] == "de":
                record["fluent_review"] = "Maintainer"
        self.assertEqual(records, updated)

    def test_review_map_is_explicit(self):
        self.assertEqual(
            STATUS.FLUENT_REVIEW,
            {
                "en_GB": "Maintainer",
                "it": "Maintainer",
                "de": "Users",
                "es": "Users",
                "fr": "Users",
            },
        )

    def test_marker_and_coverage_changes_do_not_infer_fluent_review(self):
        with tempfile.TemporaryDirectory() as temporary, patch.object(
            STATUS, "EXPECTED_LOCALES", ("it",)
        ):
            root = Path(temporary)
            po = root / "po"
            po.mkdir()
            self.write_fixture(po, "LINGUAS", "it\n")
            self.write_fixture(
                po, "xfce4-meowmenu-plugin.pot",
                'msgid ""\nmsgstr ""\n"Language: C\\n"\n\n'
                'msgid "known"\nmsgstr ""\n',
            )
            catalog = po / "it.po"
            cases = (
                ('msgid "known"\nmsgstr "known"\n', 0, 1),
                ('# Source-equivalent: This is a familiar product term.\n'
                 'msgid "known"\nmsgstr "known"\n', 1, 0),
                ('msgid "known"\nmsgstr "conosciuto"\n', 1, 0),
            )
            header = ('msgid ""\nmsgstr ""\n"Language: it\\n"\n\n')
            for entry, accepted, review_needed in cases:
                with self.subTest(entry=entry):
                    catalog.write_text(header + entry, encoding="utf-8")
                    record = STATUS.inventory(root)[0]
                    self.assertEqual(record["accepted"], accepted)
                    self.assertEqual(record["review_needed"], review_needed)
                    self.assertEqual(
                        record["fluent_review"], "Maintainer"
                    )

    def test_catalog_credits_do_not_use_generic_placeholders(self):
        for catalog in (ROOT / "po").glob("*.po"):
            content = catalog.read_text(encoding="utf-8")
            self.assertNotRegex(
                content,
                r'msgstr(?:\[\d+\])? "(?:translator-credits|Translator credits)"',
            )

    def test_localization_audit_self_test(self):
        self.assertTrue(AUDIT.run_self_test())


if __name__ == "__main__":
    unittest.main()
