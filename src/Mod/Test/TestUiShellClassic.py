# SPDX-License-Identifier: LGPL-2.1-or-later
# SPDX-FileNotice: Part of the FreeCAD project.

"""GUI regression tests for Classic toolbar presenter visibility and contextual edit toolbars."""

import unittest

import FreeCAD as App
import FreeCADGui as Gui
from PySide import QtCore, QtWidgets

TOOLBARS_PARAM_PATH = "User parameter:BaseApp/MainWindow/Toolbars"


def _pump_gui(timeout_ms=60):
    QtWidgets.QApplication.processEvents()
    Gui.updateGui()
    if timeout_ms > 0:
        loop = QtCore.QEventLoop()
        QtCore.QTimer.singleShot(timeout_ms, loop.quit)
        loop.exec()
    QtWidgets.QApplication.processEvents()


def _find_toolbar(name):
    mw = Gui.getMainWindow()
    if mw is None:
        return None
    for tb in mw.findChildren(QtWidgets.QToolBar):
        if tb.objectName() == name:
            return tb
    return None


def _get_saved_bool_map(param_grp):
    saved = {}
    for tp, key, val in param_grp.GetContents() or []:
        if tp == "Boolean":
            saved[key] = bool(val)
    return saved


class TestUiShellClassic(unittest.TestCase):
    def setUp(self):
        super().setUp()
        if Gui.getMainWindow() is None:
            self.skipTest("MainWindow not available")

        self._toolbars_grp = App.ParamGet(TOOLBARS_PARAM_PATH)
        self._orig_bools = _get_saved_bool_map(self._toolbars_grp)
        orig_wb = Gui.activeWorkbench().name() if Gui.activeWorkbench() is not None else None

        self.addCleanup(self._restore_toolbar_params)
        if orig_wb:
            self.addCleanup(self._activate_workbench, orig_wb)

    def _activate_workbench(self, wb_name):
        current = Gui.activeWorkbench()
        if current is None or current.name() != wb_name:
            Gui.activateWorkbench(wb_name)
        _pump_gui(60)

    def _restore_toolbar_params(self):
        current_bools = _get_saved_bool_map(self._toolbars_grp)
        for key in set(current_bools) - set(self._orig_bools):
            self._toolbars_grp.RemBool(key)
        for key, val in self._orig_bools.items():
            self._toolbars_grp.SetBool(key, val)
        _pump_gui(160)

    def _cleanup_document(self, doc_name):
        if Gui.ActiveDocument is not None:
            Gui.ActiveDocument.resetEdit()
            _pump_gui(60)
        if Gui.Control.activeDialog() is not None:
            Gui.Control.closeDialog()
            _pump_gui(60)
        if doc_name in App.listDocuments():
            App.closeDocument(doc_name)
            _pump_gui(60)

    def test_toolbar_visibility_persists_across_workbench_switches(self):
        self._toolbars_grp.RemBool("Solids")
        self._activate_workbench("PartWorkbench")

        solids_tb = _find_toolbar("Solids")
        self.assertIsNotNone(solids_tb)
        self.assertTrue(solids_tb.toggleViewAction().isVisible())
        self.assertTrue(solids_tb.isVisible())

        # User hides "Solids", then switches workbench -> saveState() must persist False.
        solids_tb.hide()
        _pump_gui(40)
        self.assertFalse(solids_tb.isVisible())

        self._activate_workbench("PartDesignWorkbench")
        self.assertFalse(self._toolbars_grp.GetBool("Solids", True))

        # Returning to PartWorkbench must keep "Solids" hidden while keeping its toggle available.
        self._activate_workbench("PartWorkbench")
        solids_tb = _find_toolbar("Solids")
        self.assertTrue(solids_tb.toggleViewAction().isVisible())
        self.assertFalse(solids_tb.isVisible())

        # User re-shows "Solids", switches away and back -> must persist True.
        solids_tb.show()
        _pump_gui(40)
        self._activate_workbench("PartDesignWorkbench")
        self.assertTrue(self._toolbars_grp.GetBool("Solids", False))

        self._activate_workbench("PartWorkbench")
        self.assertTrue(_find_toolbar("Solids").isVisible())

    def test_parameter_change_restores_toolbar_visibility(self):
        self._toolbars_grp.RemBool("Boolean Tools")
        self._activate_workbench("PartWorkbench")

        bool_tb = _find_toolbar("Boolean Tools")
        self.assertIsNotNone(bool_tb)
        self.assertTrue(bool_tb.isVisible())

        # Parameter change triggers ToolBarManager's 100 ms restore timer.
        self._toolbars_grp.SetBool("Boolean Tools", False)
        _pump_gui(180)
        self.assertFalse(bool_tb.isVisible())

        self._toolbars_grp.SetBool("Boolean Tools", True)
        _pump_gui(180)
        self.assertTrue(bool_tb.isVisible())

    def test_sketcher_edit_mode_switches_and_persists_contextual_toolbars(self):
        for name in ("Sketcher", "Structure", "Geometries", "Constraints", "B-Spline Tools"):
            self._toolbars_grp.RemBool(name)

        self._activate_workbench("SketcherWorkbench")
        doc = App.newDocument("UiShellClassicSketcherTest")
        self.addCleanup(self._cleanup_document, doc.Name)

        sketch = doc.addObject("Sketcher::SketchObject", "Sketch")
        doc.recompute()
        _pump_gui(60)

        for non_edit_name in ("Sketcher", "Structure"):
            tb = _find_toolbar(non_edit_name)
            self.assertIsNotNone(tb, non_edit_name)
            self.assertTrue(tb.toggleViewAction().isVisible(), non_edit_name)
            self.assertTrue(tb.isVisible(), non_edit_name)

        for edit_name in ("Geometries", "Constraints", "B-Spline Tools"):
            tb = _find_toolbar(edit_name)
            self.assertIsNotNone(tb, edit_name)
            self.assertFalse(tb.toggleViewAction().isVisible(), edit_name)
            self.assertFalse(tb.isVisible(), edit_name)

        # Session 1: default enter/leave edit mode switches toolbars and persists default True.
        Gui.activeDocument().setEdit(sketch.Name)
        _pump_gui(100)

        for non_edit_name in ("Sketcher", "Structure"):
            tb = _find_toolbar(non_edit_name)
            self.assertFalse(tb.toggleViewAction().isVisible(), non_edit_name)
            self.assertFalse(tb.isVisible(), non_edit_name)

        # ForceHidden on "Structure" must not overwrite its saved user preference with False.
        self.assertTrue(self._toolbars_grp.GetBool("Structure", True))

        for edit_name in ("Geometries", "Constraints", "B-Spline Tools"):
            tb = _find_toolbar(edit_name)
            self.assertTrue(tb.toggleViewAction().isVisible(), edit_name)
            self.assertTrue(tb.isVisible(), edit_name)

        Gui.activeDocument().resetEdit()
        _pump_gui(100)
        if Gui.Control.activeDialog() is not None:
            Gui.Control.closeDialog()
            _pump_gui(60)

        self.assertTrue(self._toolbars_grp.GetBool("B-Spline Tools", False))

        for non_edit_name in ("Sketcher", "Structure"):
            tb = _find_toolbar(non_edit_name)
            self.assertTrue(tb.toggleViewAction().isVisible(), non_edit_name)
            self.assertTrue(tb.isVisible(), non_edit_name)

        for edit_name in ("Geometries", "Constraints", "B-Spline Tools"):
            tb = _find_toolbar(edit_name)
            self.assertFalse(tb.toggleViewAction().isVisible(), edit_name)
            self.assertFalse(tb.isVisible(), edit_name)

        # Session 2: hide one edit-mode toolbar while editing, then leave edit mode -> saves False.
        Gui.activeDocument().setEdit(sketch.Name)
        _pump_gui(100)

        bspline_tb = _find_toolbar("B-Spline Tools")
        bspline_tb.hide()
        _pump_gui(40)

        Gui.activeDocument().resetEdit()
        _pump_gui(100)
        if Gui.Control.activeDialog() is not None:
            Gui.Control.closeDialog()
            _pump_gui(60)

        self.assertFalse(self._toolbars_grp.GetBool("B-Spline Tools", True))

        # Session 3: re-entering edit mode keeps "B-Spline Tools" hidden while showing "Geometries".
        Gui.activeDocument().setEdit(sketch.Name)
        _pump_gui(100)

        geom_tb = _find_toolbar("Geometries")
        self.assertTrue(geom_tb.toggleViewAction().isVisible())
        self.assertTrue(geom_tb.isVisible())

        bspline_tb = _find_toolbar("B-Spline Tools")
        self.assertTrue(bspline_tb.toggleViewAction().isVisible())
        self.assertFalse(bspline_tb.isVisible())
