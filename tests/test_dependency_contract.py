#!/usr/bin/env python3
"""Static dependency-boundary and package/workflow contract checks."""

import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class DependencyContractTests(unittest.TestCase):
    def test_optional_integrations_are_feature_switches(self):
        options = (ROOT / "meson_options.txt").read_text(encoding="utf-8")
        meson = (ROOT / "meson.build").read_text(encoding="utf-8")
        for option in ("accountsservice", "gtk-layer-shell"):
            self.assertRegex(
                options,
                rf"(?s){re.escape(option)}.*?type: 'feature'.*?value: 'auto'",
            )
        self.assertIn(
            "required: get_option('accountsservice')",
            meson,
        )
        self.assertIn(
            "required: get_option('gtk-layer-shell')",
            meson,
        )

    def test_core_ci_build_disables_optional_integrations(self):
        workflow = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        optional = workflow.split("  no-optional-deps:", maxsplit=1)[1]
        for flag in (
            "-Daccountsservice=disabled",
            "-Dgtk-layer-shell=disabled",
        ):
            self.assertIn(flag, optional)
        self.assertIn("meson test -C build --print-errorlogs", optional)

    def test_distribution_packages_use_the_core_fallback(self):
        control = (ROOT / "debian/control").read_text(encoding="utf-8")
        rules = (ROOT / "debian/rules").read_text(encoding="utf-8")
        spec = (ROOT / "dist/rpm/xfce4-meowmenu-plugin.spec").read_text(
            encoding="utf-8"
        )
        pkgbuild = (ROOT / "dist/arch/PKGBUILD").read_text(encoding="utf-8")
        for content in (control, spec, pkgbuild):
            self.assertNotRegex(content, r"(?i)\baccountsservice\b.*(?:depends|requires|recommends)")
            self.assertNotRegex(content, r"(?i)\bgtk-layer-shell\b.*(?:depends|requires|recommends)")
        for flag in (
            "-Daccountsservice=disabled",
            "-Dgtk-layer-shell=disabled",
        ):
            self.assertIn(flag, rules)
            self.assertIn(flag, spec)
            self.assertIn(flag, pkgbuild)

    def test_libxfce4ui_transition_boundary(self):
        meson = (ROOT / "meson.build").read_text(encoding="utf-8")
        boundaries = re.findall(
            r"libxfce4ui\.version\(\)\.version_compare\('(< 4\.21\.0)'\)",
            meson,
        )
        self.assertEqual(boundaries, ["< 4.21.0"])

    def test_debian_declares_direct_exo_contract(self):
        control = (ROOT / "debian/control").read_text(encoding="utf-8")
        source, binary = control.split("\nPackage:", maxsplit=1)
        self.assertRegex(source, r"(?m)^ libexo-2-dev,$")
        self.assertRegex(source, r"(?m)^ git,$")
        self.assertRegex(binary, r"(?m)^ exo-utils,$")

    def test_debian_jobs_resolve_the_manifest(self):
        workflow = (
            ROOT / ".github/workflows/packaging.yml"
        ).read_text(encoding="utf-8")
        self.assertIn("mk-build-deps --install --remove", workflow)
        self.assertIn("dpkg-query -W libexo-2-dev", workflow)
        self.assertNotIn("debian-exo-negative", workflow)
        bootstrap = workflow.split(
            "- name: Install Debian package bootstrap tools", maxsplit=1
        )[1].split("- name:", maxsplit=1)[0]
        self.assertNotIn("libexo-2-dev", bootstrap)
        self.assertNotIn("libxfce4ui-2-dev", bootstrap)

    def test_fedora_declares_build_and_helper_contract(self):
        spec = (
            ROOT / "dist/rpm/xfce4-meowmenu-plugin.spec"
        ).read_text(encoding="utf-8")
        self.assertRegex(spec, r"(?m)^BuildRequires:\s+pkgconfig\(exo-2\)$")
        self.assertRegex(spec, r"(?m)^BuildRequires:\s+/usr/bin/git$")
        self.assertRegex(spec, r"(?m)^Requires:\s+/usr/bin/exo-open$")

    def test_arch_keeps_exo_in_runtime_depends(self):
        pkgbuild = (
            ROOT / "dist/arch/PKGBUILD"
        ).read_text(encoding="utf-8")
        depends = re.search(r"(?ms)^depends=\((.*?)\)\n", pkgbuild)
        self.assertIsNotNone(depends)
        self.assertRegex(depends.group(1), r"'exo'")
        makedepends = re.search(r"(?ms)^makedepends=\((.*?)\)\n", pkgbuild)
        self.assertIsNotNone(makedepends)
        self.assertRegex(makedepends.group(1), r"'git'")
        build_helper = (
            ROOT / "build-aux/arch/build-package.sh"
        ).read_text(encoding="utf-8")
        self.assertRegex(build_helper, r"makepkg\s+\\\n\s+--syncdeps")
        self.assertNotIn("meson test -C", build_helper)
        self.assertIn('dirname "${BASH_SOURCE[0]}"', build_helper)
        self.assertIn(
            '"${script_dir}/../compat/assert-dependency-regime.sh"',
            build_helper,
        )
        self.assertNotIn('dirname "$0"', build_helper)
        source_helper = (
            ROOT / "build-aux/arch/prepare-source.sh"
        ).read_text(encoding="utf-8")
        self.assertIn('package_version="${MEOWMENU_PACKAGE_VERSION:-}"', source_helper)
        self.assertIn(
            '"${package_version}" != "${news_version}"',
            source_helper,
        )

    def test_arch_check_uses_an_isolated_gtk_environment(self):
        pkgbuild = (
            ROOT / "dist/arch/PKGBUILD"
        ).read_text(encoding="utf-8")
        checkdepends = re.search(r"(?ms)^checkdepends=\((.*?)\)\n", pkgbuild)
        self.assertIsNotNone(checkdepends)
        for package in ("xorg-server-xvfb", "xorg-xauth"):
            self.assertRegex(checkdepends.group(1), rf"'{re.escape(package)}'")
        check = re.search(r"(?ms)^check\(\) \{(.*?)^\}\n", pkgbuild)
        self.assertIsNotNone(check)
        for environment in (
            "GTK_THEME=Adwaita",
            "GDK_BACKEND=x11",
            "MEOWMENU_REQUIRE_DISPLAY=1",
            "MEOWMENU_REQUIRE_XFCONF=1",
        ):
            self.assertIn(environment, check.group(1))
        self.assertIn(
            "xvfb-run -a meson test -C build --print-errorlogs",
            check.group(1),
        )

    def test_fedora_and_arch_keep_positive_package_checks(self):
        workflow = (
            ROOT / ".github/workflows/packaging.yml"
        ).read_text(encoding="utf-8")
        self.assertIn("dnf -y builddep", workflow)
        self.assertNotIn("fedora-exo-negative", workflow)
        self.assertNotIn("arch-exo-negative", workflow)
        self.assertIn("build-aux/arch/build-package.sh", workflow)
        self.assertIn("build-aux/arch/smoke-install.sh", workflow)
        self.assertIn("installed-action-smoke.sh", workflow)

    def test_arch_smoke_checks_optional_dependencies_in_package_metadata(self):
        smoke = (
            ROOT / "build-aux/arch/smoke-install.sh"
        ).read_text(encoding="utf-8")
        self.assertIn('tar -xOf "${pkg}" .PKGINFO', smoke)
        self.assertIn(
            "^depend = (accountsservice|gtk-layer-shell)([<=>]|$)",
            smoke,
        )
        self.assertNotIn("pacman -Q accountsservice", smoke)
        self.assertNotIn("pacman -Q gtk-layer-shell", smoke)

    def test_routine_ci_keeps_six_proportionate_checks(self):
        workflow = (ROOT / ".github/workflows/ci.yml").read_text(encoding="utf-8")
        build = workflow.split("  build:", maxsplit=1)[1].split(
            "\n  sanitizers:",
            maxsplit=1,
        )[0]
        self.assertIn("distro: [ubuntu-26.04, debian-13, fedora-45]", build)
        self.assertIn("name: build (${{ matrix.distro }})", build)
        self.assertIn("--buildtype=debugoptimized", build)
        self.assertNotIn("matrix.buildtype", build)

        optional = workflow.split("  no-optional-deps:", maxsplit=1)[1]
        self.assertIn("-Daccountsservice=disabled", optional)
        self.assertIn("-Dgtk-layer-shell=disabled", optional)
        for provider in ("bc", "qalc", "gcalccmd"):
            self.assertIn(provider, optional)
        self.assertIn("meson test -C build --print-errorlogs", optional)

        self.assertNotIn("xfce-source-stack:", workflow)

    def test_full_runs_enforce_resources_and_independent_selection(self):
        ci = (ROOT / ".github/workflows/ci.yml").read_text()
        steps = ci.split("- name: Meson test\n")[1:]
        self.assertEqual(len(steps), 3)
        for block in steps:
            run = block.split("\n\n", 1)[0]
            for flag in ("MEOWMENU_REQUIRE_DISPLAY", "MEOWMENU_REQUIRE_XFCONF"):
                self.assertIn(flag + ": '1'", run)
            self.assertIn("test_suite_metrics.py --verify", run)
            self.assertIn("exit \"$status\"", run)
        for recipe in ("debian/rules", "dist/rpm/xfce4-meowmenu-plugin.spec",
                       "dist/arch/PKGBUILD"):
            text = (ROOT / recipe).read_text()
            for item in ("MEOWMENU_REQUIRE_DISPLAY=1", "MEOWMENU_REQUIRE_XFCONF=1",
                         "xvfb-run -a", "intro-tests.json", "testlog.json",
                         "test_suite_metrics.py", "--verify"):
                self.assertIn(item, text, recipe)
            if recipe == "dist/arch/PKGBUILD":
                self.assertIn(
                    '"${srcdir}/${pkgname}-${_upstream_version}/tests/test_suite_metrics.py"',
                    text,
                )
        helper = (ROOT / "build-aux/compat/assert-dependency-regime.sh").read_text()
        self.assertIn("intro-tests.json", helper)
        self.assertNotIn("configured=$((executed", helper)

    def test_release_package_ordering_is_derived_from_selected_version(self):
        workflow = (
            ROOT / ".github/workflows/packaging.yml"
        ).read_text(encoding="utf-8")
        self.assertIn('stable_debian="${DEBIAN_VERSION%%~rc*}-1"', workflow)
        self.assertIn('stable_rpm="${RPM_VERSION%%~rc*}"', workflow)
        self.assertIn('stable_arch="${EXPECTED_ARCH_VERSION%%rc*}"', workflow)
        self.assertIn(
            'rpmbuild -ba --define "meowmenu_testlog ${testlog}"',
            workflow,
        )
        self.assertIn('test -s "$testlog"', workflow)
        self.assertIn(
            "xfce4-meowmenu-plugin-${RPM_VERSION}-1.fc45.x86_64.rpm",
            workflow,
        )
        self.assertIn(
            "rpm -qf --qf '%{NAME}\\n' /usr/bin/exo-open",
            workflow,
        )
        self.assertNotIn(
            'find "$HOME/rpmbuild/BUILD" -path',
            workflow,
        )
        spec = (
            ROOT / "dist/rpm/xfce4-meowmenu-plugin.spec"
        ).read_text(encoding="utf-8")
        self.assertIn(
            "%{?meowmenu_testlog:cp -p "
            "redhat-linux-build/meson-logs/testlog.txt %{meowmenu_testlog}}",
            spec,
        )
        self.assertIn(
            "if rpm.vercmp('${RPM_VERSION}', '${stable_rpm}') >= 0 then",
            workflow,
        )
        self.assertNotIn(
            "rpm.vercmp('${RPM_VERSION}', '${stable_rpm}') < 0 or",
            workflow,
        )
        for obsolete in ("0.9.0~rc2", "0.9.0rc2", "RC1 must precede RC2"):
            self.assertNotIn(obsolete, workflow)


if __name__ == "__main__":
    unittest.main()
