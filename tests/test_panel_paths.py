#!/usr/bin/env python3
"""Exercise source installation with panel layouts independent of the host."""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


HELPER = Path(__file__).resolve().parents[1] / "build-aux" / "panel-paths.py"
PLUGINS = "xfce4/panel/plugins"


class PanelPathsTest(unittest.TestCase):
    def setUp(self):
        self.metadata = tempfile.TemporaryDirectory()
        self.addCleanup(self.metadata.cleanup)
        self.env = dict(os.environ, PKG_CONFIG_PATH=self.metadata.name,
                        XDG_DATA_HOME="/home/test/.local/share",
                        XDG_DATA_DIRS="/usr/local/share:/usr/share")
        self.env.pop("PKG_CONFIG_SYSROOT_DIR", None)

    def panel(self, version, prefix, libdir, datadir="share"):
        """Supply the panel metadata that a native setup would read."""
        self.paths = [prefix, f"{prefix}/{libdir}", f"{prefix}/{datadir}", version]
        pc = Path(self.metadata.name) / "libxfce4panel-2.0.pc"
        pc.write_text(
            f"prefix={prefix}\nlibdir={prefix}/{libdir}\ndatarootdir={prefix}/{datadir}\n"
            f"Name: Panel\nDescription: Test panel\nVersion: {version}\n",
            encoding="utf-8",
        )

    def check_paths(self, libdir, datadir, expected, *, use_pkg_config=False):
        """Check both destinations together, including the diagnostic on failure."""
        command = [sys.executable, HELPER, "--check", f"{libdir}/{PLUGINS}", f"{datadir}/{PLUGINS}"]
        if not use_pkg_config:
            command.extend(["--panel", *self.paths])
        result = subprocess.run(
            command, env=self.env, capture_output=True, text=True,
        )
        self.assertEqual(result.returncode, 0 if expected else 1, result.stderr)
        if not expected:
            self.assertIn("Add New Items", result.stdout)

    def test_native_defaults_are_relocatable(self):
        for version, libdir in (("4.18.1", "lib"), ("4.20.7", "lib/aarch64-linux-gnu"),
                                ("4.21.4-dev", "lib64")):
            with self.subTest(version=version):
                self.panel(version, "/opt/xfce", libdir, "data/share")
                output = subprocess.check_output([sys.executable, HELPER], env=self.env, text=True)
                self.assertEqual(output.splitlines(), [
                    "prefix=/opt/xfce", f"libdir={libdir}", "datadir=data/share",
                ])
                self.check_paths(f"/opt/xfce/{libdir}", "/opt/xfce/data/share", True)

    def test_fixed_directories_ignore_xdg(self):
        self.panel("4.18.1", "/usr", "lib64")
        self.check_paths("/usr/local/lib64", "/usr/local/share", False, use_pkg_config=True)
        self.check_paths("/usr/lib64", "/usr/local/share", False)
        self.check_paths("/usr/lib", "/usr/share", False)
        self.check_paths("/usr/lib64", "/usr/share", True)

    def test_xdg_requires_a_matching_pair(self):
        self.panel("4.20.7", "/usr", "lib/aarch64-linux-gnu")
        self.check_paths("/usr/local/lib/aarch64-linux-gnu", "/usr/local/share", True,
                         use_pkg_config=True)
        self.check_paths("/usr/local/lib", "/usr/local/share", False)
        self.env["XDG_DATA_DIRS"] = "/usr/share"
        self.check_paths("/usr/local/lib/aarch64-linux-gnu", "/usr/local/share", False)

    def test_development_panel_custom_data_suffix(self):
        self.panel("4.21.4-dev", "/opt/xfce", "lib64", "data/share")
        self.env["XDG_DATA_DIRS"] = "/opt/test/data/share:/usr/share"
        self.check_paths("/opt/test/lib64", "/opt/test/data/share", True)
        self.check_paths("/usr/lib64", "/usr/share", False)


if __name__ == "__main__":
    unittest.main()
