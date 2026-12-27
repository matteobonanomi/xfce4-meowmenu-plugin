#!/usr/bin/env python3
"""Choose native install defaults and check Xfce panel plugin discovery."""

import argparse
import os
from pathlib import Path
import shlex
import subprocess
import sys


def panel_variable(name):
    """Read the native panel's pkg-config metadata before Meson sets defaults."""
    command = shlex.split(os.environ.get("PKG_CONFIG") or "pkg-config")
    option = "--modversion" if name == "version" else "--variable=" + name
    try:
        result = subprocess.run(
            command + [option, "libxfce4panel-2.0"], capture_output=True, text=True
        )
    except FileNotFoundError:
        # A native file can supply a different tool to Meson's dependency().
        return ""
    return result.stdout.strip() if result.returncode == 0 else ""


def native_paths():
    """Use the panel's data root when its .pc file omits datadir."""
    prefix = panel_variable("prefix")
    libdir = panel_variable("libdir")
    datadir = panel_variable("datadir") or panel_variable("datarootdir")
    return Path(prefix), Path(libdir), Path(datadir or prefix + "/share")


def print_defaults(prefix, libdir, datadir):
    """Keep directory defaults relative so an explicit prefix relocates both."""
    if not prefix.is_absolute():
        # A native file may supply pkg-config only after project() runs.
        print("prefix=/usr/local")
        return
    print("prefix=" + str(prefix))
    for name, directory in (("libdir", libdir), ("datadir", datadir)):
        if prefix in directory.parents:
            print(name + "=" + str(directory.relative_to(prefix)))


def discoverable(prefix, libdir, datadir, version, module_dir, desktop_dir):
    """Check the paired library and data directories scanned by the panel."""
    suffix = Path("xfce4/panel/plugins")
    if (module_dir, desktop_dir) == (libdir / suffix, datadir / suffix):
        return True

    # From 4.20 the panel can derive a matching library directory for
    # each XDG data directory using the suffixes of its own build paths.
    major, minor, *_ = version.split(".")
    if (int(major), int(minor)) < (4, 20):
        return False
    if prefix not in datadir.parents or prefix not in libdir.parents:
        return False
    data_suffix = datadir.relative_to(prefix).parts
    lib_suffix = libdir.relative_to(prefix)
    system = os.environ.get("XDG_DATA_DIRS") or "/usr/local/share:/usr/share"
    user = os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share"
    for entry in [user, *system.split(":")]:
        data = Path(os.path.normpath(entry))
        if not data.is_absolute() or data / suffix != desktop_dir:
            continue
        if data.parts[-len(data_suffix):] == data_suffix:
            base = data.parents[len(data_suffix) - 1]
            return base / lib_suffix / suffix == module_dir
    return False


def main():
    """Print Meson defaults or diagnose an existing pair of install paths."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", nargs=2, type=Path, metavar=("MODULE_DIR", "DESKTOP_DIR"))
    parser.add_argument("--panel", nargs=4, metavar=("PREFIX", "LIBDIR", "DATADIR", "VERSION"))
    args = parser.parse_args()
    if not args.check:
        print_defaults(*native_paths())
        return 0

    if args.panel:
        prefix, libdir, datadir = map(Path, args.panel[:3])
        version = args.panel[3]
    else:
        prefix, libdir, datadir = native_paths()
        version = panel_variable("version")

    if not version or not all(path.is_absolute() for path in (prefix, libdir, datadir)):
        print("Cannot determine the Xfce panel installation directories.")
        return 1
    if not discoverable(prefix, libdir, datadir, version, *args.check):
        print(f"Xfce panel {version} may miss Meow Menu in Add New Items. "
              f"Configure a fresh build with --prefix={shlex.quote(str(prefix))} "
              f"--libdir={shlex.quote(str(libdir))} --datadir={shlex.quote(str(datadir))}.")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
