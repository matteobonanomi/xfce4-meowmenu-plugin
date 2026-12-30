#!/usr/bin/env python3

import importlib.util
import re
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
HELPER = ROOT / "build-aux" / "repository-presentation.py"
SPEC = importlib.util.spec_from_file_location("repository_presentation", HELPER)
PRESENTATION = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PRESENTATION)


class RepositoryPresentationTest(unittest.TestCase):
    @staticmethod
    def write_residue_fixture(root, entries):
        fixture = root / "tests/fixtures/repository_presentation_residue.txt"
        fixture.parent.mkdir(parents=True)
        fixture.write_text("\n".join(entries) + "\n", encoding="utf-8")

    def test_tracked_presentation_policy(self):
        self.assertEqual(PRESENTATION.violations(ROOT), [])

    def test_repository_scan_rejects_real_workflow_leak(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            self.write_residue_fixture(root, [])
            (root / "source.cpp").write_text(
                "// See " + "spec" + ".md for the implementation.\n",
                encoding="utf-8",
            )
            errors = PRESENTATION.workflow_reference_violations(root)
            self.assertTrue(any("workflow document" in error for error in errors))

    def test_repository_scan_rejects_nonexistent_test_reference(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            self.write_residue_fixture(root, [])
            (root / "source.cpp").write_text(
                "// Covered by test_" + "missing.cpp.\n",
                encoding="utf-8",
            )
            errors = PRESENTATION.workflow_reference_violations(root)
            self.assertTrue(any("nonexistent test source" in error for error in errors))

    def test_repository_scan_rejects_added_residue_occurrence(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            fingerprint = PRESENTATION.normalized_fingerprint(".spec" + "ify/*")
            self.write_residue_fixture(
                root,
                [f".gitignore\t{fingerprint}\t1"],
            )
            (root / ".gitignore").write_text(
                ".spec" + "ify/*\n.spec" + "ify/*\n",
                encoding="utf-8",
            )
            self.assertNotEqual(PRESENTATION.workflow_reference_violations(root), [])

    def test_repository_scan_allows_residue_line_movement(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            specify = ".spec" + "ify/*"
            agents = ".agents/*"
            self.write_residue_fixture(
                root,
                [
                    f".gitignore\t{PRESENTATION.normalized_fingerprint(specify)}\t1",
                    f".gitignore\t{PRESENTATION.normalized_fingerprint(agents)}\t1",
                ],
            )
            (root / ".gitignore").write_text(
                "# Private trees\n\n" + specify + "\n\n\n" + agents + "\n",
                encoding="utf-8",
            )
            self.assertEqual(PRESENTATION.workflow_reference_violations(root), [])

    def test_gitless_source_tree_ignores_build_output(self):
        for parent in (None, ROOT / "build" if (ROOT / "build").exists() else ROOT):
            with self.subTest(parent=parent), tempfile.TemporaryDirectory(dir=parent) as tmp:
                root = Path(tmp)
                for entry in ("README.md", "dev/docs/ci.md", "build/generated.md",
                              "dev/docs/other.md"):
                    path = root / entry
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_text("# Clean", encoding="utf-8")
                files = sorted(path for path, _ in PRESENTATION.repository_files(root))
                self.assertEqual(files, ["README.md", "dev/docs/ci.md"])
                document = root / "README.md"
                document.write_text("// Covered by test_missing.cpp.", encoding="utf-8")
                errors = PRESENTATION.workflow_reference_violations(root)
                self.assertTrue(any("README.md:1" in error for error in errors), errors)
                document.write_text("# Clean", encoding="utf-8")
                self.assertEqual(PRESENTATION.workflow_reference_violations(root), [])

    def test_selected_maintainer_note_is_in_presentation_scope(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            note = root / "dev/docs"
            note.mkdir(parents=True)
            (note / "ci.md").write_text("Current CI.\n", encoding="utf-8")
            self.assertEqual(
                [relative for relative, _path in PRESENTATION.repository_files(root)],
                ["dev/docs/ci.md"],
            )

    def test_localization_assistance_and_automated_fluency_claims_are_rejected(self):
        assistance = PRESENTATION.localization_claim_violations(
            "docs/translations.md", "French translations were machine-assisted."
        )
        fluent = PRESENTATION.localization_claim_violations(
            "docs/faq.md", "Automated checks certify French as fluent-reviewed."
        )
        self.assertTrue(any("assistance provenance" in error for error in assistance))
        self.assertTrue(any("automated fluent-quality claim" in error for error in fluent))
        self.assertEqual(
            PRESENTATION.localization_claim_violations(
                "docs/known-limitations.md",
                "Automated checks do not assign fluent review.",
            ),
            [],
        )

    def test_catalog_header_attribution_is_preserved_and_entry_claims_are_checked(self):
        catalog = (
            "# Translators:\n"
            "# Ada Translator <ada@example.org>, 2026\n"
            "msgid \"\"\n"
            "msgstr \"\"\n"
            "\"Language: fr\\n\"\n"
            "\"X-Generator: Poedit 3.6\\n\"\n\n"
            "msgid \"Welcome\"\n"
            "msgstr \"Bienvenue\"\n"
        )
        self.assertEqual(
            PRESENTATION.localization_claim_violations("po/fr.po", catalog), []
        )
        assisted_entry = catalog + (
            "# The French translation was AI-assisted.\n"
            "msgid \"Search\"\n"
            "msgstr \"Rechercher\"\n"
        )
        errors = PRESENTATION.localization_claim_violations("po/fr.po", assisted_entry)
        self.assertTrue(any("assistance provenance" in error for error in errors))

    def test_compiled_bug_report_route_is_current(self):
        meson = (ROOT / "meson.build").read_text(encoding="utf-8")
        self.assertIn(
            'PACKAGE_BUGREPORT="https://github.com/'
            'matteobonanomi/xfce4-meowmenu-plugin/issues"',
            meson,
        )

    def test_appstream_identity_is_repository_owned(self):
        metainfo = ROOT / (
            "data/metainfo/"
            "io.github.matteobonanomi.xfce4-meowmenu-plugin.metainfo.xml"
        )
        self.assertTrue(metainfo.is_file())
        self.assertIn(
            "<id>io.github.matteobonanomi.xfce4-meowmenu-plugin</id>",
            metainfo.read_text(encoding="utf-8"),
        )

    def test_about_translator_credit_is_guarded(self):
        plugin = (ROOT / "panel-plugin/core/plugin.cpp").read_text(encoding="utf-8")
        self.assertIn('_("translator-credits")', plugin)
        self.assertIn("g_strstrip(credits)", plugin)
        self.assertIn('g_strcmp0(credits, "translator-credits")', plugin)
        self.assertIn("*credits != '\\0'", plugin)
        self.assertIn("gtk_about_dialog_set_translator_credits(about, credits)", plugin)

    def test_appstream_developer_name_is_not_localized(self):
        metainfo = ROOT / (
            "data/metainfo/"
            "io.github.matteobonanomi.xfce4-meowmenu-plugin.metainfo.xml"
        )
        self.assertIn(
            '<name translate="no">Matteo Bonanomi</name>',
            metainfo.read_text(encoding="utf-8"),
        )

    def test_localization_sources_cover_preset_and_metadata_files(self):
        potfiles = (ROOT / "po/POTFILES").read_text(encoding="utf-8").splitlines()
        self.assertIn("panel-plugin/presets/preset-builtins.cpp", potfiles)
        self.assertIn("panel-plugin/presets/preset-io.cpp", potfiles)
        self.assertIn(
            "data/metainfo/io.github.matteobonanomi.xfce4-meowmenu-plugin.metainfo.xml",
            potfiles,
        )
        for message_free in (
            "panel-plugin/launcher/category-button.cpp",
            "panel-plugin/launcher/command.cpp",
            "panel-plugin/ui/icon-renderer.cpp",
            "panel-plugin/ui/launcher-icon-view.cpp",
            "panel-plugin/ui/launcher-tree-view.cpp",
            "panel-plugin/presets/preset.cpp",
            "panel-plugin/profile.cpp",
            "panel-plugin/search/query.cpp",
            "panel-plugin/core/resizer.cpp",
        ):
            self.assertNotIn(message_free, potfiles)

    def test_appstream_uses_gettext_merge_target(self):
        meson = (ROOT / "meson.build").read_text(encoding="utf-8")
        self.assertIn("i18n.merge_file(", meson)
        self.assertIn("type: 'xml'", meson)
        self.assertIn("po_dir: 'po'", meson)
        self.assertNotIn("install_data(\n  'data' / 'metainfo'", meson)

    def test_appstream_locale_merge_and_fallback_artifacts(self):
        metainfo = ROOT / (
            "data/metainfo/"
            "io.github.matteobonanomi.xfce4-meowmenu-plugin.metainfo.xml"
        )
        pot = (ROOT / "po/xfce4-meowmenu-plugin.pot").read_text(encoding="utf-8")
        self.assertNotIn("Matteo Bonanomi", pot)
        with tempfile.TemporaryDirectory() as temporary:
            for locale in ("it", "ca@valencia", "sr@latin"):
                output = Path(temporary) / f"{locale}.xml"
                subprocess.run(
                    [
                        "msgfmt",
                        "--xml",
                        "-l",
                        locale,
                        "--template",
                        str(metainfo),
                        str(ROOT / "po" / f"{locale}.po"),
                        "--output",
                        str(output),
                    ],
                    check=True,
                )
                merged = output.read_text(encoding="utf-8")
                self.assertIn(
                    "<id>io.github.matteobonanomi.xfce4-meowmenu-plugin</id>",
                    merged,
                )
                self.assertIn(
                    '<name translate="no">Matteo Bonanomi</name>',
                    merged,
                )
                self.assertNotIn('xml:lang="it"><name>Matteo Bonanomi', merged)

            italian = (Path(temporary) / "it.xml").read_text(encoding="utf-8")
            self.assertIn(
                '<summary xml:lang="it">Plugin di menu moderno per il pannello Xfce</summary>',
                italian,
            )
            for locale in ("ca@valencia", "sr@latin"):
                fallback = (Path(temporary) / f"{locale}.xml").read_text(
                    encoding="utf-8"
                )
                self.assertIn(
                    "<summary>Modern menu launcher plugin for the Xfce panel</summary>",
                    fallback,
                )

    def test_release_guide_is_evergreen_and_automatic(self):
        releasing = (ROOT / "RELEASING.md").read_text(encoding="utf-8")
        self.assertIn("Automatic publication", releasing)
        self.assertIn("annotated or lightweight", releasing)
        self.assertIn("becomes public automatically", releasing)
        self.assertIn("Existing-tag recovery", releasing)
        self.assertIn("Select `main`", releasing)
        self.assertNotRegex(releasing, r"\bv\d+\.\d+\.\d+(?:-rc\d+)?\b")
        for retired in (
            "Private candidate workflow",
            "Authorization exactly",
            "live-evidence URL",
            "release-candidate versions are published as prereleases",
        ):
            self.assertNotIn(retired, releasing)

    def test_public_dependency_text_has_no_internal_workflow_ids(self):
        documents = [ROOT / "README.md", *(ROOT / "docs").glob("*.md")]
        forbidden = re.compile(
            re.escape(".spec" + "ify/")
            + r"|\b(?:FR|SC|T)\-\d{3}\b|"
            + re.escape("Spec" + "-Kit")
        )
        for document in documents:
            self.assertIsNone(
                forbidden.search(document.read_text(encoding="utf-8")),
                document,
            )

    def test_readme_describes_release_packages_without_arch_binary(self):
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        self.assertRegex(
            " ".join(readme.split()),
            r"native packages for Ubuntu.+Debian.+Fedora",
        )
        self.assertIn("source archive", readme)
        self.assertIn("SHA256SUMS", readme)
        self.assertRegex(readme, r"(?i)Arch.{0,100}(?:AUR|not attached)")

    def test_keyboard_document_describes_the_supported_model(self):
        keyboard = (ROOT / "docs/keyboard-navigation.md").read_text(encoding="utf-8")
        for required in ("Tab", "Backspace", "Ctrl+Tab", "Wayland"):
            self.assertIn(required, keyboard)
        for obsolete in (
            "canonical focus-area cycling",
            ".spec" + "ify/",
            "Spec" + "-Kit",
        ):
            self.assertNotIn(obsolete, keyboard)

    def test_current_configuration_and_upgrade_presentation(self):
        configuration = (ROOT / "docs/configuration.md").read_text(encoding="utf-8")
        presets = (ROOT / "docs/presets.md").read_text(encoding="utf-8")
        installation = (ROOT / "docs/installation.md").read_text(encoding="utf-8")
        testing = (ROOT / "docs/testing.md").read_text(encoding="utf-8")

        for required in ("show profile", "show session controls", "left", "right", "horizontal"):
            self.assertIn(required, configuration.lower())
        for retired in (
            "`profile-position`",
            "`commands-position`",
            "`unified-bar`",
            "Grid columns",
            "Grid rows",
        ):
            self.assertNotIn(retired, configuration)
        self.assertRegex(presets, r"(?i)Classic|Modern|Minimal|Full Screen")
        for document in (presets, installation, testing):
            self.assertNotRegex(
                document,
                r"(?i)one-time reset|resets exactly once|legacy[- ]key|"
                r"retired (?:layout|sidebar|grid)",
            )

    def test_current_release_surfaces_use_news_or_no_version_seed(self):
        news = (ROOT / "NEWS").read_text(encoding="utf-8")
        current_version = news.split(maxsplit=1)[0]
        surfaces = (
            ".github/SECURITY.md",
            ".github/ISSUE_TEMPLATE/bug-report.yml",
            ".github/ISSUE_TEMPLATE/compatibility-report.yml",
            "dist/rpm/xfce4-meowmenu-plugin.spec",
            "dist/arch/PKGBUILD",
        )
        stale = re.compile(r"\b(?:0\.9\.0(?:-rc\d+)?|1\.0\.0-rc1)\b")
        for relative in surfaces:
            content = (ROOT / relative).read_text(encoding="utf-8")
            self.assertIsNone(stale.search(content), relative)
        self.assertRegex(current_version, r"^\d+\.\d+\.\d+(?:-rc\d+)?$")

    def test_synthetic_fixture_versions_are_not_current_claims(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "NEWS").write_text(
                "0.8.1 (2026-08-17)\n=====\n",
                encoding="utf-8",
            )
            fixture = root / "tests"
            fixture.mkdir()
            (fixture / "release-fixture.txt").write_text(
                "Synthetic version 9.9.9-rc4\n",
                encoding="utf-8",
            )
            self.assertEqual(PRESENTATION.current_state_violations(root), [])

    def test_public_pages_reject_retired_controls_but_allow_editorial_growth(self):
        forbidden = re.compile(
            r"(?i)one-time reset|resets exactly once|legacy[- ]key|"
            r"historical upgrade|retired (?:layout|sidebar|grid)"
        )
        for document in (ROOT / "docs").glob("*.md"):
            self.assertIsNone(
                forbidden.search(document.read_text(encoding="utf-8")),
                document,
            )


if __name__ == "__main__":
    unittest.main()
