# SPDX-License-Identifier: LGPL-2.1-or-later
# SPDX-FileNotice: Part of the FreeCAD project.

"""GUI startup recovery tests for Switchable UI Shells (sentinel, install exception, safe mode, CLI override)."""

import json
import os
from pathlib import Path
import subprocess
import tempfile
import textwrap
import unittest
import xml.etree.ElementTree as ET

import FreeCADGui as Gui
from PySide import QtCore


def _write_shells_user_cfg(cfg_path: Path, active_shell: str, startup_pending=None) -> None:
    root = ET.Element("FCParameters")
    root_grp = ET.SubElement(root, "FCParamGroup", {"Name": "Root"})
    base_app = ET.SubElement(root_grp, "FCParamGroup", {"Name": "BaseApp"})
    prefs = ET.SubElement(base_app, "FCParamGroup", {"Name": "Preferences"})
    shells = ET.SubElement(prefs, "FCParamGroup", {"Name": "Shells"})

    active_el = ET.SubElement(shells, "FCText", {"Name": "Active"})
    active_el.text = active_shell

    if startup_pending is not None:
        ET.SubElement(
            shells,
            "FCBool",
            {"Name": "StartupPending", "Value": "1" if startup_pending else "0"},
        )

    cfg_path.parent.mkdir(parents=True, exist_ok=True)
    ET.ElementTree(root).write(cfg_path, encoding="UTF-8", xml_declaration=True)


def _read_shells_state_from_cfg(cfg_path: Path) -> dict:
    tree = ET.parse(cfg_path)
    shells = tree.getroot().find(
        "./FCParamGroup[@Name='Root']/FCParamGroup[@Name='BaseApp']/"
        "FCParamGroup[@Name='Preferences']/FCParamGroup[@Name='Shells']"
    )
    if shells is None:
        return {"active": None, "startupPending": None}

    active_el = shells.find("./FCText[@Name='Active']")
    pending_el = shells.find("./FCBool[@Name='StartupPending']")
    return {
        "active": (active_el.text or "") if active_el is not None else None,
        "startupPending": (
            pending_el.attrib.get("Value") == "1" if pending_el is not None else None
        ),
    }


PROBE_SCRIPT = textwrap.dedent("""
    import json, os, sys, traceback
    try:
        import FreeCAD as App
        import FreeCADGui as Gui
        from PySide import QtCore, QtWidgets

        def pump(ms=60):
            QtWidgets.QApplication.processEvents()
            Gui.updateGui()
            loop = QtCore.QEventLoop()
            QtCore.QTimer.singleShot(ms, loop.quit)
            loop.exec()
            QtWidgets.QApplication.processEvents()

        mw = Gui.getMainWindow()
        mw.showNormal()
        pump(60)
        Gui.activateWorkbench("PartWorkbench")
        pump(60)

        bars = {tb.objectName(): tb for tb in mw.findChildren(QtWidgets.QToolBar)}
        shells_grp = App.ParamGet("User parameter:BaseApp/Preferences/Shells")
        pending_in_mem = shells_grp.GetBool("StartupPending", False)

        out = {
            "activeShell": Gui.activeShell(),
            "hasModernHost": mw.findChild(QtWidgets.QToolBar, "ModernShellHost") is not None,
            "solidsToolbarVisible": bool(bars["Solids"].isVisible()) if "Solids" in bars else None,
            "startupPendingInMemory": bool(pending_in_mem),
        }
        with open(os.environ["FC_SHELL_RESULT_JSON"], "w", encoding="utf-8") as fh:
            json.dump(out, fh)

        mw.setProperty("QuitOnClosed", True)
        mw.close()
    except Exception:
        traceback.print_exc(file=sys.stderr)
        sys.stderr.flush()
        os._exit(1)
    """)


class TestUiShellRecovery(unittest.TestCase):
    def setUp(self):
        super().setUp()
        if Gui.getMainWindow() is None:
            self.skipTest("MainWindow not available")
        self._freecad_bin = QtCore.QCoreApplication.applicationFilePath()
        if not self._freecad_bin or not Path(self._freecad_bin).is_file():
            self.skipTest("FreeCAD executable path not available")

    def _make_isolated_home(self):
        tmp = tempfile.TemporaryDirectory(prefix="fc_shell_recovery_")
        self.addCleanup(tmp.cleanup)
        return Path(tmp.name)

    def _launch_probe(self, home_dir: Path, cfg_path: Path | None, extra_args=None, extra_env=None):
        script_path = home_dir / "probe_recovery.py"
        result_path = home_dir / "probe_result.json"
        if result_path.exists():
            result_path.unlink()
        script_path.write_text(PROBE_SCRIPT, encoding="utf-8")

        env = os.environ.copy()
        env["FREECAD_USER_HOME"] = str(home_dir)
        env["FC_SHELL_RESULT_JSON"] = str(result_path)
        env["LC_ALL"] = "C.UTF-8"
        env.setdefault("QT_QPA_PLATFORM", "offscreen")
        if extra_env:
            env.update(extra_env)

        cmd = [self._freecad_bin]
        if cfg_path is not None:
            cmd.extend(["--user-cfg", str(cfg_path)])
        if extra_args:
            cmd.extend(extra_args)
        cmd.append(str(script_path))

        proc = subprocess.run(cmd, env=env, text=True, capture_output=True, timeout=120)
        if proc.returncode != 0:
            raise AssertionError(
                f"Child FreeCAD exited with {proc.returncode}\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}"
            )
        return json.loads(result_path.read_text(encoding="utf-8"))

    def test_sentinel_left_set_recovers_to_classic(self):
        home_dir = self._make_isolated_home()
        cfg_path = home_dir / "user.cfg"
        _write_shells_user_cfg(cfg_path, "Modern", startup_pending=True)

        res = self._launch_probe(home_dir, cfg_path)
        self.assertEqual(res["activeShell"], "Classic")
        self.assertFalse(res["hasModernHost"])
        self.assertTrue(res["solidsToolbarVisible"])
        self.assertFalse(res["startupPendingInMemory"])

        persisted = _read_shells_state_from_cfg(cfg_path)
        self.assertEqual(persisted["active"], "Classic")
        self.assertFalse(bool(persisted["startupPending"]))

    def test_healthy_modern_startup_clears_sentinel_for_subsequent_launches(self):
        home_dir = self._make_isolated_home()
        cfg_path = home_dir / "user.cfg"
        _write_shells_user_cfg(cfg_path, "Modern")

        first = self._launch_probe(home_dir, cfg_path)
        self.assertEqual(first["activeShell"], "Modern")
        self.assertTrue(first["hasModernHost"])
        self.assertFalse(first["solidsToolbarVisible"])
        self.assertFalse(first["startupPendingInMemory"])

        second = self._launch_probe(home_dir, cfg_path)
        self.assertEqual(second["activeShell"], "Modern")
        self.assertTrue(second["hasModernHost"])

    def test_install_exception_falls_back_to_classic_without_half_installed_shell(self):
        home_dir = self._make_isolated_home()
        cfg_path = home_dir / "user.cfg"
        _write_shells_user_cfg(cfg_path, "Modern")

        res = self._launch_probe(
            home_dir,
            cfg_path,
            extra_env={"FC_SHELL_TEST_FAIL_INSTALL": "1"},
        )
        self.assertEqual(res["activeShell"], "Classic")
        self.assertFalse(res["hasModernHost"])
        self.assertTrue(res["solidsToolbarVisible"])
        self.assertFalse(res["startupPendingInMemory"])

        persisted = _read_shells_state_from_cfg(cfg_path)
        self.assertFalse(bool(persisted["startupPending"]))

    def test_safe_mode_forces_classic(self):
        home_dir = self._make_isolated_home()
        cfg_path = home_dir / "user.cfg"
        _write_shells_user_cfg(cfg_path, "Modern")

        res = self._launch_probe(
            home_dir,
            cfg_path,
            extra_args=["--safe-mode", "--ui-shell", "Modern"],
        )
        self.assertEqual(res["activeShell"], "Classic")
        self.assertFalse(res["hasModernHost"])
        self.assertTrue(res["solidsToolbarVisible"])

    def test_cli_ui_shell_override_is_session_only(self):
        home_dir = self._make_isolated_home()
        cfg_path = home_dir / "user.cfg"

        # Stored = Modern, CLI = classic -> session runs Classic, stored remains Modern.
        _write_shells_user_cfg(cfg_path, "Modern")
        res_classic = self._launch_probe(
            home_dir,
            cfg_path,
            extra_args=["--ui-shell", "classic"],
        )
        self.assertEqual(res_classic["activeShell"], "Classic")
        self.assertFalse(res_classic["hasModernHost"])
        self.assertEqual(_read_shells_state_from_cfg(cfg_path)["active"], "Modern")

        # Stored = Classic, CLI = Modern -> session runs Modern, stored remains Classic.
        _write_shells_user_cfg(cfg_path, "Classic")
        res_modern = self._launch_probe(
            home_dir,
            cfg_path,
            extra_args=["--ui-shell", "Modern"],
        )
        self.assertEqual(res_modern["activeShell"], "Modern")
        self.assertTrue(res_modern["hasModernHost"])
        self.assertEqual(_read_shells_state_from_cfg(cfg_path)["active"], "Classic")
