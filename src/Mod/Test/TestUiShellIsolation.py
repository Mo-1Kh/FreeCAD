# SPDX-License-Identifier: LGPL-2.1-or-later
# SPDX-FileNotice: Part of the FreeCAD project.

"""GUI tests for per-shell layout parameter isolation, Std_SwitchShell, and Classic-Modern-Classic round trip."""

import json
import os
from pathlib import Path
import subprocess
import tempfile
import textwrap
import unittest
import xml.etree.ElementTree as ET

import FreeCAD as App
import FreeCADGui as Gui
from PySide import QtCore, QtWidgets


def _pump_gui(timeout_ms=60):
    QtWidgets.QApplication.processEvents()
    Gui.updateGui()
    if timeout_ms > 0:
        loop = QtCore.QEventLoop()
        QtCore.QTimer.singleShot(timeout_ms, loop.quit)
        loop.exec()
    QtWidgets.QApplication.processEvents()


def _canonical_xml_bytes(elem):
    if elem is None:
        return None
    raw = ET.tostring(elem, encoding="utf-8")
    return ET.canonicalize(raw).encode("utf-8")


def _find_param_group(root, *names):
    cur = root.find("./FCParamGroup[@Name='Root']")
    for name in names:
        if cur is None:
            return None
        cur = cur.find(f"./FCParamGroup[@Name='{name}']")
    return cur


def _set_shell_active_in_cfg(cfg_path: Path, shell_name: str) -> None:
    tree = ET.parse(cfg_path)
    doc_root = tree.getroot()
    root_grp = doc_root.find("./FCParamGroup[@Name='Root']")
    assert root_grp is not None

    def _ensure_group(parent, name):
        grp = parent.find(f"./FCParamGroup[@Name='{name}']")
        if grp is None:
            grp = ET.SubElement(parent, "FCParamGroup", {"Name": name})
        return grp

    base_app = _ensure_group(root_grp, "BaseApp")
    prefs = _ensure_group(base_app, "Preferences")
    shells = _ensure_group(prefs, "Shells")
    active = shells.find("./FCText[@Name='Active']")
    if active is None:
        active = ET.SubElement(shells, "FCText", {"Name": "Active"})
    active.text = shell_name
    tree.write(cfg_path, encoding="UTF-8", xml_declaration=True)


def _extract_classic_layout_blobs(cfg_path: Path) -> dict:
    tree = ET.parse(cfg_path)
    doc_root = tree.getroot()

    mw_grp = _find_param_group(doc_root, "BaseApp", "MainWindow")
    tux_grp = _find_param_group(doc_root, "Tux", "PersistentToolbars")
    pref_mw = _find_param_group(doc_root, "BaseApp", "Preferences", "MainWindow")

    mw_state_text = None
    mw_restored_val = None
    if pref_mw is not None:
        state_el = pref_mw.find("./FCText[@Name='MainWindowState']")
        if state_el is not None:
            mw_state_text = state_el.text or ""
        restored_el = pref_mw.find("./FCBool[@Name='WindowStateRestored']")
        if restored_el is not None:
            mw_restored_val = restored_el.attrib.get("Value")

    return {
        "BaseApp/MainWindow_xml": _canonical_xml_bytes(mw_grp),
        "Tux/PersistentToolbars_xml": _canonical_xml_bytes(tux_grp),
        "MainWindowState": mw_state_text,
        "WindowStateRestored": mw_restored_val,
    }


def _run_freecad_session(
    freecad_bin: str, home_dir: Path, cfg_path: Path, script_code: str, extra_args=None
):
    script_path = home_dir / "driver_session.py"
    result_path = home_dir / "driver_result.json"
    if result_path.exists():
        result_path.unlink()
    body = textwrap.indent(textwrap.dedent(script_code).strip("\n"), "    ")
    wrapped = (
        "import os, sys, traceback\n"
        "try:\n"
        f"{body}\n"
        "except Exception:\n"
        "    traceback.print_exc(file=sys.stderr)\n"
        "    sys.stderr.flush()\n"
        "    os._exit(1)\n"
    )
    script_path.write_text(wrapped, encoding="utf-8")

    env = os.environ.copy()
    env["FREECAD_USER_HOME"] = str(home_dir)
    env["FC_SHELL_RESULT_JSON"] = str(result_path)
    env["LC_ALL"] = "C.UTF-8"
    env.setdefault("QT_QPA_PLATFORM", "offscreen")

    cmd = [freecad_bin, "--user-cfg", str(cfg_path)]
    if extra_args:
        cmd.extend(extra_args)
    cmd.append(str(script_path))

    proc = subprocess.run(cmd, env=env, text=True, capture_output=True, timeout=60)
    if proc.returncode != 0:
        raise AssertionError(
            f"Child FreeCAD exited with {proc.returncode}\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}"
        )
    if not result_path.is_file():
        raise AssertionError(
            f"Driver script did not write result JSON\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}"
        )
    return json.loads(result_path.read_text(encoding="utf-8"))


class TestUiShellIsolation(unittest.TestCase):
    def setUp(self):
        super().setUp()
        if Gui.getMainWindow() is None:
            self.skipTest("MainWindow not available")

    def test_public_shell_api_and_commands_registered(self):
        shells = Gui.listShells()
        self.assertEqual(shells, ["Classic", "Modern"])
        self.assertIn(Gui.activeShell(), shells)
        self.assertIn("Std_SwitchShell", Gui.listCommands())

        mw = Gui.getMainWindow()
        switch_btn = mw.findChild(QtWidgets.QAbstractButton, "SwitchUiShellButton")
        self.assertIsNotNone(switch_btn)
        expected_target = "Modern" if Gui.activeShell() == "Classic" else "Classic"
        self.assertEqual(switch_btn.property("targetShellId"), expected_target)
        self.assertIn(expected_target, switch_btn.text())

        opened = {"ok": False}

        def _dismiss():
            modal = QtWidgets.QApplication.activeModalWidget()
            if modal is not None:
                opened["ok"] = True
                modal.reject()

        QtCore.QTimer.singleShot(60, _dismiss)
        switch_btn.click()
        _pump_gui(40)
        self.assertTrue(opened["ok"])

    def test_std_switch_shell_dialog_persists_choice_without_live_mutation(self):
        prefs_grp = App.ParamGet("User parameter:BaseApp/Preferences")
        had_shells_grp = prefs_grp.HasGroup("Shells")
        orig_active = None
        if had_shells_grp:
            shells_grp = prefs_grp.GetGroup("Shells")
            for tp, key, val in shells_grp.GetContents() or []:
                if tp == "String" and key == "Active":
                    orig_active = str(val)
                    break

        def _restore():
            if not had_shells_grp:
                if prefs_grp.HasGroup("Shells"):
                    prefs_grp.RemGroup("Shells")
            else:
                grp = prefs_grp.GetGroup("Shells")
                if orig_active is None:
                    grp.RemString("Active")
                else:
                    grp.SetString("Active", orig_active)

        self.addCleanup(_restore)

        active_before = Gui.activeShell()

        def _click_restart_later():
            modal = QtWidgets.QApplication.activeModalWidget()
            self.assertIsNotNone(modal)
            modern_radio = modal.findChild(QtWidgets.QRadioButton, "ShellOption:Modern")
            self.assertIsNotNone(modern_radio)
            modern_radio.setChecked(True)
            box = modal.findChild(QtWidgets.QDialogButtonBox)
            self.assertIsNotNone(box)
            clicked = False
            for btn in box.buttons():
                if box.buttonRole(btn) == QtWidgets.QDialogButtonBox.ApplyRole:
                    btn.click()
                    clicked = True
                    break
            self.assertTrue(clicked)

        QtCore.QTimer.singleShot(80, _click_restart_later)
        Gui.runCommand("Std_SwitchShell")
        _pump_gui(40)

        self.assertEqual(
            App.ParamGet("User parameter:BaseApp/Preferences/Shells").GetString("Active", ""),
            "Modern",
        )
        # Restart-only in v1: activeShell() for the current session must not change mid-session.
        self.assertEqual(Gui.activeShell(), active_before)

        def _click_cancel():
            modal = QtWidgets.QApplication.activeModalWidget()
            self.assertIsNotNone(modal)
            classic_radio = modal.findChild(QtWidgets.QRadioButton, "ShellOption:Classic")
            self.assertIsNotNone(classic_radio)
            classic_radio.setChecked(True)
            modal.reject()

        QtCore.QTimer.singleShot(80, _click_cancel)
        Gui.runCommand("Std_SwitchShell")
        _pump_gui(40)

        self.assertEqual(
            App.ParamGet("User parameter:BaseApp/Preferences/Shells").GetString("Active", ""),
            "Modern",
        )

    def test_classic_modern_classic_round_trip_and_byte_isolation(self):
        freecad_bin = QtCore.QCoreApplication.applicationFilePath()
        if not freecad_bin or not Path(freecad_bin).is_file():
            self.skipTest("FreeCAD executable path not available")

        tmp_dir_obj = tempfile.TemporaryDirectory(prefix="fc_shell_isolation_")
        self.addCleanup(tmp_dir_obj.cleanup)
        home_dir = Path(tmp_dir_obj.name)
        cfg_path = home_dir / "user.cfg"

        # 1. Classic session: customize toolbar visibility, dock visibility, Tux state, and save.
        classic_init = _run_freecad_session(
            freecad_bin,
            home_dir,
            cfg_path,
            """
            import json, os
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
            mw.move(0, 0)
            mw.resize(1400, 850)
            pump(80)

            Gui.activateWorkbench("PartWorkbench")
            pump(80)

            bars = {tb.objectName(): tb for tb in mw.findChildren(QtWidgets.QToolBar)}
            bars["Solids"].hide()
            bars["Boolean Tools"].show()
            pump(40)

            # Switch away and back so ToolBarManager::saveState() persists toolbar choices.
            Gui.activateWorkbench("PartDesignWorkbench")
            pump(60)
            Gui.activateWorkbench("PartWorkbench")
            pump(60)

            docks = {dw.objectName(): dw for dw in mw.findChildren(QtWidgets.QDockWidget)}
            if "Report view" in docks:
                docks["Report view"].show()
            if "Python console" in docks:
                docks["Python console"].hide()
            pump(60)

            import PersistentToolbarsGui
            PersistentToolbarsGui.onSave()
            pump(40)

            bars = {tb.objectName(): tb for tb in mw.findChildren(QtWidgets.QToolBar)}
            docks = {dw.objectName(): dw for dw in mw.findChildren(QtWidgets.QDockWidget)}
            out = {
                "activeShell": Gui.activeShell(),
                "hasModernHost": mw.findChild(QtWidgets.QToolBar, "ModernShellHost") is not None,
                "solidsVisible": bool(bars["Solids"].isVisible()),
                "booleanVisible": bool(bars["Boolean Tools"].isVisible()),
                "reportDockVisible": bool(docks["Report view"].isVisible()) if "Report view" in docks else None,
            }
            with open(os.environ["FC_SHELL_RESULT_JSON"], "w", encoding="utf-8") as fh:
                json.dump(out, fh)

            mw.setProperty("QuitOnClosed", True)
            mw.close()
            """,
        )

        self.assertEqual(classic_init["activeShell"], "Classic")
        self.assertFalse(classic_init["hasModernHost"])
        self.assertFalse(classic_init["solidsVisible"])
        self.assertTrue(classic_init["booleanVisible"])
        self.assertTrue(classic_init["reportDockVisible"])

        classic_blobs_before = _extract_classic_layout_blobs(cfg_path)
        self.assertIsNotNone(classic_blobs_before["BaseApp/MainWindow_xml"])
        self.assertIsNotNone(classic_blobs_before["Tux/PersistentToolbars_xml"])
        self.assertTrue(classic_blobs_before["MainWindowState"])

        # 2. Modern session: flip toolbar & dock choices, exercise Sketcher edit mode, close & save.
        _set_shell_active_in_cfg(cfg_path, "Modern")
        modern_run = _run_freecad_session(
            freecad_bin,
            home_dir,
            cfg_path,
            """
            import json, os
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
            mw.move(0, 0)
            mw.resize(1400, 850)
            pump(80)

            Gui.activateWorkbench("PartWorkbench")
            pump(80)

            host = mw.findChild(QtWidgets.QToolBar, "ModernShellHost")
            bars = {tb.objectName(): tb for tb in mw.findChildren(QtWidgets.QToolBar)}
            solids_parked = not bars["Solids"].isVisible()
            boolean_parked = not bars["Boolean Tools"].isVisible()

            def is_projected_in_tabs(toolbar_name):
                model = Gui.Shell.dumpModel()
                return any(toolbar_name in tab["sourceToolbars"] for tab in model["tabs"])

            stub_solids_initial = is_projected_in_tabs("Solids")
            stub_boolean_initial = is_projected_in_tabs("Boolean Tools")

            # Set opposite visibility choices in Modern's own layout namespace.
            modern_tb_grp = App.ParamGet("User parameter:BaseApp/Preferences/Shells/Modern/Toolbars")
            modern_tb_grp.SetBool("Solids", True)
            modern_tb_grp.SetBool("Boolean Tools", False)
            pump(180)

            stub_solids_after = is_projected_in_tabs("Solids")
            stub_boolean_after = is_projected_in_tabs("Boolean Tools")

            # Exercise Sketcher edit mode in Modern.
            Gui.activateWorkbench("SketcherWorkbench")
            pump(80)
            doc = App.newDocument("ModernIsolationSketch")
            sketch = doc.addObject("Sketcher::SketchObject", "Sketch")
            doc.recompute()
            pump(60)
            Gui.activeDocument().setEdit(sketch.Name)
            pump(100)
            stub_geom_in_edit = is_projected_in_tabs("Geometries")
            Gui.activeDocument().resetEdit()
            pump(100)
            if Gui.Control.activeDialog() is not None:
                Gui.Control.closeDialog()
                pump(60)
            App.closeDocument(doc.Name)
            pump(60)

            Gui.activateWorkbench("PartWorkbench")
            pump(80)

            # Flip dock visibility to opposite of Classic.
            docks = {dw.objectName(): dw for dw in mw.findChildren(QtWidgets.QDockWidget)}
            if "Report view" in docks:
                docks["Report view"].hide()
            if "Python console" in docks:
                docks["Python console"].show()
            pump(60)

            # Even if Tux callbacks are invoked directly, Classic guard must make them no-ops.
            import PersistentToolbarsGui
            PersistentToolbarsGui.onSave()
            pump(40)

            out = {
                "activeShell": Gui.activeShell(),
                "hostVisible": bool(host is not None and host.isVisible()),
                "solidsObjectPreserved": "Solids" in bars,
                "booleanObjectPreserved": "Boolean Tools" in bars,
                "solidsParked": solids_parked,
                "booleanParked": boolean_parked,
                "stubSolidsInitial": stub_solids_initial,
                "stubBooleanInitial": stub_boolean_initial,
                "stubSolidsAfter": stub_solids_after,
                "stubBooleanAfter": stub_boolean_after,
                "stubGeomInEdit": stub_geom_in_edit,
            }
            with open(os.environ["FC_SHELL_RESULT_JSON"], "w", encoding="utf-8") as fh:
                json.dump(out, fh)

            mw.setProperty("QuitOnClosed", True)
            mw.close()
            """,
        )

        self.assertEqual(modern_run["activeShell"], "Modern")
        self.assertTrue(modern_run["hostVisible"])
        self.assertTrue(modern_run["solidsObjectPreserved"])
        self.assertTrue(modern_run["booleanObjectPreserved"])
        self.assertTrue(modern_run["solidsParked"])
        self.assertTrue(modern_run["booleanParked"])
        self.assertTrue(modern_run["stubSolidsInitial"])
        self.assertTrue(modern_run["stubBooleanInitial"])
        self.assertTrue(modern_run["stubSolidsAfter"])
        self.assertFalse(modern_run["stubBooleanAfter"])
        self.assertTrue(modern_run["stubGeomInEdit"])

        # Assert Classic layout groups are 100% byte-identical after the Modern session (G4).
        classic_blobs_after_modern = _extract_classic_layout_blobs(cfg_path)
        self.assertEqual(
            classic_blobs_before["BaseApp/MainWindow_xml"],
            classic_blobs_after_modern["BaseApp/MainWindow_xml"],
        )
        self.assertEqual(
            classic_blobs_before["Tux/PersistentToolbars_xml"],
            classic_blobs_after_modern["Tux/PersistentToolbars_xml"],
        )
        self.assertEqual(
            classic_blobs_before["MainWindowState"],
            classic_blobs_after_modern["MainWindowState"],
        )
        self.assertEqual(
            classic_blobs_before["WindowStateRestored"],
            classic_blobs_after_modern["WindowStateRestored"],
        )

        # Confirm Modern wrote its own layout state under BaseApp/Preferences/Shells/Modern.
        tree = ET.parse(cfg_path)
        modern_grp = _find_param_group(tree.getroot(), "BaseApp", "Preferences", "Shells", "Modern")
        self.assertIsNotNone(modern_grp)
        self.assertIsNotNone(modern_grp.find("./FCText[@Name='MainWindowState']"))
        self.assertIsNotNone(modern_grp.find("./FCParamGroup[@Name='Toolbars']"))

        # 3. Classic round-trip session: switching back to Classic restores Classic layout intact.
        _set_shell_active_in_cfg(cfg_path, "Classic")
        classic_round_trip = _run_freecad_session(
            freecad_bin,
            home_dir,
            cfg_path,
            """
            import json, os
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
            pump(80)

            Gui.activateWorkbench("PartWorkbench")
            pump(80)

            bars = {tb.objectName(): tb for tb in mw.findChildren(QtWidgets.QToolBar)}
            docks = {dw.objectName(): dw for dw in mw.findChildren(QtWidgets.QDockWidget)}
            out = {
                "activeShell": Gui.activeShell(),
                "hasModernHost": mw.findChild(QtWidgets.QToolBar, "ModernShellHost") is not None,
                "solidsVisible": bool(bars["Solids"].isVisible()),
                "booleanVisible": bool(bars["Boolean Tools"].isVisible()),
                "reportDockVisible": bool(docks["Report view"].isVisible()) if "Report view" in docks else None,
            }
            with open(os.environ["FC_SHELL_RESULT_JSON"], "w", encoding="utf-8") as fh:
                json.dump(out, fh)

            mw.setProperty("QuitOnClosed", True)
            mw.close()
            """,
        )

        self.assertEqual(classic_round_trip["activeShell"], "Classic")
        self.assertFalse(classic_round_trip["hasModernHost"])
        self.assertFalse(classic_round_trip["solidsVisible"])
        self.assertTrue(classic_round_trip["booleanVisible"])
        self.assertTrue(classic_round_trip["reportDockVisible"])
