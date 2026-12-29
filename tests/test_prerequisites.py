"""Check actual process status with selected desktop resources removed."""

import os
import subprocess
import sys
from pathlib import Path


def expect(binary, code, reason, *args, **changes):
    env = dict(os.environ, GDK_BACKEND="x11")
    for key in ("DISPLAY", "WAYLAND_DISPLAY", "MEOWMENU_REQUIRE_DISPLAY",
                "MEOWMENU_REQUIRE_XFCONF"):
        env.pop(key, None)
    env.update(changes)
    child = subprocess.run([binary, *args], env=env, text=True, timeout=15,
                           stderr=subprocess.STDOUT, stdout=subprocess.PIPE)
    if child.returncode != code or reason not in child.stdout:
        raise AssertionError((binary.name, changes, code, child.returncode, child.stdout))


def main(directory):
    for name in ("calculator_result", "launcher_icon_view", "favorites_page",
                 "launcher_safeguard_lifecycle", "settings_dispatch",
                 "settings_dialog_lifecycle", "category_activation",
                 "window_transactions", "result_surfaces",
                 "result_drag_contract", "plugin_lifecycle", "settings_lifecycle"):
        binary = directory / ("test_" + name)
        expect(binary, 77, "SKIP")
        expect(binary, 1, "required GTK display", MEOWMENU_REQUIRE_DISPLAY="1")
    matrix = directory / "test_contract_matrix"
    for case in ("category", "relayout"):
        expect(matrix, 77, "SKIP", "--case=" + case)
        expect(matrix, 1, "required GTK", "--case=" + case, MEOWMENU_REQUIRE_DISPLAY="1")
    expect(matrix, 0, "", "--case=keyboard", MEOWMENU_REQUIRE_DISPLAY="1")
    for display in ("0", "1"):
        for service in ("0", "1"):
            flags = dict(PATH="/nonexistent", MEOWMENU_REQUIRE_DISPLAY=display,
                         MEOWMENU_REQUIRE_XFCONF=service)
            expect(directory / "test_preset_xfconf", 1 if service == "1" else 77,
                   "Xfconf" if service == "1" else "SKIP", **flags)
            required = "1" in (display, service)
            expect(directory / "test_settings_dispatch", 1 if required else 77,
                   "required" if required else "SKIP", **flags)
    expect(directory / "test_settings_dispatch", 1, "unsafe", TMPDIR="/dev/null")
    # Exercise abnormal termination only when the private service can start.
    probe = subprocess.run([directory / "test_fixture_isolation", "--signal"],
                           timeout=15, capture_output=True, text=True)
    if probe.returncode == 77 and "SKIP" in probe.stdout:
        print(probe.stdout)
    elif probe.returncode != 1 or "signal 15" not in probe.stderr:
        raise AssertionError((probe.returncode, probe.stderr))


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
