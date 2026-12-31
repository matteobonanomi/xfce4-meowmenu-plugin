#!/usr/bin/env python3

import importlib.util
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

from release_fixtures import write_news


ROOT = Path(__file__).resolve().parents[1]
HELPER = ROOT / "build-aux" / "news-version.py"
SPEC = importlib.util.spec_from_file_location("news_version", HELPER)
NEWS_VERSION = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(NEWS_VERSION)


class NewsVersionTest(unittest.TestCase):
    def test_distribution_seeds_are_aligned_with_news(self):
        news_version, _date = NEWS_VERSION.parse_top_entry(ROOT / "NEWS")
        self.assertRegex(news_version, r"^1\.\d+\.\d+$")
        expected = NEWS_VERSION.native_versions(news_version)
        control = (ROOT / "debian/changelog").read_text(encoding="utf-8")
        spec = (ROOT / "dist/rpm/xfce4-meowmenu-plugin.spec").read_text(
            encoding="utf-8"
        )
        pkgbuild = (ROOT / "dist/arch/PKGBUILD").read_text(encoding="utf-8")
        self.assertIn(f"xfce4-meowmenu-plugin ({expected['debian']})", control)
        self.assertIn(f"Version:        {expected['rpm']}", spec)
        self.assertIn(f"_upstream_version={news_version}", pkgbuild)
        self.assertIn(f"pkgver={expected['arch']}", pkgbuild)
        self.assertIn("-Daccountsservice=disabled", pkgbuild)
        self.assertIn("-Dgtk-layer-shell=disabled", pkgbuild)

    def test_historical_package_versions(self):
        """Keep old tag and package formats readable for release recovery."""
        for number in ("2", "12"):
            self.assertEqual(NEWS_VERSION.native_versions(f"1.0.0-rc{number}"), {
                "tag": f"v1.0.0-rc{number}",
                "debian": f"1.0.0~rc{number}-1",
                "rpm": f"1.0.0~rc{number}",
                "rpm_release": "1",
                "arch": f"1.0.0rc{number}",
                "arch_release": "1",
            })

    def test_unsupported_versions_are_rejected(self):
        for version in ("1.0", "1.0.0-beta1", "v1.0.0", "1.0.0-rc"):
            with self.subTest(version=version):
                with self.assertRaisesRegex(ValueError, "Unsupported release version"):
                    NEWS_VERSION.native_versions(version)

    def test_malformed_first_header_is_not_skipped(self):
        with tempfile.TemporaryDirectory() as temporary:
            news = Path(temporary) / "NEWS"
            news.write_text(
                "1.2.3 (2026-07-xx)\n=====\n\n1.2.2 (2026-07-11)\n",
                encoding="utf-8",
            )
            with self.assertRaisesRegex(ValueError, "Malformed top NEWS entry"):
                NEWS_VERSION.parse_top_entry(news)

    def test_invalid_calendar_date_is_rejected(self):
        with tempfile.TemporaryDirectory() as temporary:
            news = write_news(Path(temporary) / "NEWS", date="2026-02-31")
            with self.assertRaisesRegex(ValueError, "Invalid release date"):
                NEWS_VERSION.parse_top_entry(news)

    def test_cli_outputs_all_native_versions(self):
        with tempfile.TemporaryDirectory() as temporary:
            news = write_news(Path(temporary) / "NEWS")
            expected = {
                "--version": "1.2.3",
                "--tag": "v1.2.3",
                "--debian-version": "1.2.3-1",
                "--rpm-version": "1.2.3",
                "--rpm-release": "1",
                "--arch-version": "1.2.3",
            }
            for option, value in expected.items():
                result = subprocess.run(
                    [sys.executable, str(HELPER), option, "--news", str(news)],
                    check=True,
                    text=True,
                    stdout=subprocess.PIPE,
                )
                self.assertEqual(result.stdout.strip(), value)


if __name__ == "__main__":
    unittest.main()
