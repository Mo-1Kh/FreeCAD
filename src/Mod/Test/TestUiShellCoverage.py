# SPDX-License-Identifier: LGPL-2.1-or-later
# SPDX-FileNotice: Part of the FreeCAD project.

"""GUI tests for Modern UI shell command coverage, Ribbon UI, live observation, and fallbacks."""

import json
import os
from pathlib import Path
import subprocess
import tempfile
import textwrap
import unittest

import FreeCAD as App


def _freecad_binary() -> str:
    bin_dir = Path(App.getHomePath()) / "bin"
    candidate = bin_dir / ("FreeCAD.exe" if os.name == "nt" else "FreeCAD")
    return str(candidate)


def _run_modern_session(home_dir: Path, cfg_path: Path, script_code: str, timeout: int = 240):
    script_path = home_dir / "coverage_driver.py"
    result_path = home_dir / "coverage_result.json"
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

    cmd = [
        _freecad_binary(),
        "--user-cfg",
        str(cfg_path),
        "--ui-shell",
        "Modern",
        str(script_path),
    ]
    proc = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=timeout)
    data = None
    if result_path.exists():
        data = json.loads(result_path.read_text(encoding="utf-8"))
    return proc, data


class TestUiShellCoverage(unittest.TestCase):
    """Verify Classic <= Modern command coverage, Ribbon UI behavior, and fallback rules."""

    def testAllBundledWorkbenchesAndSketcherEditModeCoverage(self):
        with tempfile.TemporaryDirectory(prefix="fc_shell_cov_") as tmp:
            home = Path(tmp)
            cfg = home / "user.cfg"

            proc, result = _run_modern_session(
                home,
                cfg,
                """
                import json, os
                from pathlib import Path
                import FreeCAD as App
                import FreeCADGui as Gui
                from PySide import QtCore, QtWidgets

                App.TestEnvironment = True

                def pump(ms=40):
                    QtWidgets.QApplication.processEvents()
                    Gui.updateGui()
                    if ms > 0:
                        loop = QtCore.QEventLoop()
                        QtCore.QTimer.singleShot(ms, loop.quit)
                        loop.exec()
                    QtWidgets.QApplication.processEvents()

                def modal_guard(delay_ms=250):
                    def _dismiss():
                        modal = QtWidgets.QApplication.activeModalWidget()
                        if modal is not None:
                            QtCore.QTimer.singleShot(0, modal, QtCore.SLOT("accept()"))
                    QtCore.QTimer.singleShot(delay_ms, _dismiss)

                def is_managed_toolbar(mw, tb):
                    if tb.metaObject().className() != "Gui::ToolBar":
                        return False
                    parent = tb.parentWidget()
                    if parent is None:
                        return False
                    sb = mw.statusBar()
                    if sb is not None and parent is sb:
                        return False
                    if parent is mw:
                        return True
                    return parent.metaObject().className() == "Gui::ToolBarAreaWidget"

                def resolve_action_command(act):
                    data_name = act.data()
                    if isinstance(data_name, str) and data_name and Gui.Command.get(data_name) is not None:
                        return data_name
                    prop_name = act.property("CommandName")
                    if isinstance(prop_name, (bytes, bytearray)):
                        prop_name = prop_name.decode("latin1", errors="ignore")
                    if isinstance(prop_name, str) and prop_name and Gui.Command.get(prop_name) is not None:
                        return prop_name
                    obj_name = act.objectName()
                    if obj_name and Gui.Command.get(obj_name) is not None:
                        return obj_name
                    menu = act.menu()
                    if menu is not None:
                        cls = menu.metaObject().className()
                        if cls == "Gui::Dialog::UndoDialog":
                            return "Std_Undo"
                        if cls == "Gui::Dialog::RedoDialog":
                            return "Std_Redo"
                    return None

                def collect_toolbar_commands(tb):
                    cmds = set()
                    for act in tb.actions():
                        if act.isSeparator():
                            continue
                        cmd = resolve_action_command(act)
                        if cmd:
                            cmds.add(cmd)
                    return cmds

                def collect_menu_commands(menu, out):
                    if menu is None:
                        return
                    for act in menu.actions():
                        if act.isSeparator():
                            continue
                        cmd = resolve_action_command(act)
                        if cmd:
                            out.add(cmd)
                        sub = act.menu()
                        if sub is not None and sub is not menu:
                            collect_menu_commands(sub, out)

                def collect_menubar_commands(mw):
                    cmds = set()
                    mb = mw.menuBar()
                    if mb is None:
                        return cmds
                    for act in mb.actions():
                        if act.isSeparator() or not act.isVisible():
                            continue
                        if act.menu() is not None:
                            collect_menu_commands(act.menu(), cmds)
                    return cmds

                def collect_classic_reachable_toolbar_commands(mw):
                    cmds = set()
                    for tb in mw.findChildren(QtWidgets.QToolBar):
                        if not is_managed_toolbar(mw, tb):
                            continue
                        toggle = tb.toggleViewAction()
                        if toggle is None or not toggle.isVisible():
                            continue
                        cmds.update(collect_toolbar_commands(tb))
                    return cmds

                def collect_modern_reachable_commands(mw, model):
                    cmds = set(model["quickAccess"])
                    if model.get("hasWorkbenchSelector"):
                        cmds.add("Std_Workbench")
                    if model.get("hasWhatsThis"):
                        cmds.add("Std_WhatsThis")
                    for tab in model["tabs"]:
                        for panel in tab["panels"]:
                            cmds.update(panel["commands"])
                    for hidden in model["hiddenToolbars"]:
                        cmds.update(hidden["commands"])
                    bars_by_name = {
                        tb.objectName(): tb
                        for tb in mw.findChildren(QtWidgets.QToolBar)
                        if is_managed_toolbar(mw, tb) and tb.objectName()
                    }
                    for fb_name in model["fallbackToolbars"]:
                        fb_bar = bars_by_name.get(fb_name)
                        if fb_bar is not None:
                            cmds.update(collect_toolbar_commands(fb_bar))
                    return cmds

                def collect_rendered_ribbon_commands(mw):
                    host = mw.findChild(QtWidgets.QToolBar, "ModernShellHost")
                    if host is None:
                        return set()
                    ribbon = host.findChild(QtWidgets.QWidget, "ModernRibbonWidget")
                    tab_bar = host.findChild(QtWidgets.QWidget, "ModernRibbonTabBar")
                    picker = host.findChild(QtWidgets.QAbstractButton, "ModernWorkbenchButton")
                    panel_row = host.findChild(QtWidgets.QWidget, "ModernRibbonPanelRow")
                    if ribbon is None or tab_bar is None or picker is None or panel_row is None:
                        return set()

                    rendered = collect_menubar_commands(mw)
                    if picker.isVisible():
                        rendered.add("Std_Workbench")

                    for panel in panel_row.findChildren(QtWidgets.QToolBar):
                        if panel.isVisible() and panel.objectName().startswith("ShellPanel:"):
                            rendered.update(collect_toolbar_commands(panel))

                    saved_index = tab_bar.property("currentIndex")
                    tab_count = tab_bar.property("count")
                    for idx in range(tab_count):
                        tab_bar.setProperty("currentIndex", idx)
                        QtWidgets.QApplication.processEvents()
                        for panel in panel_row.findChildren(QtWidgets.QToolBar):
                            if not panel.isVisible() or not panel.objectName().startswith("ShellPanel:"):
                                continue
                            rendered.update(collect_toolbar_commands(panel))
                    if saved_index >= 0 and saved_index < tab_count:
                        tab_bar.setProperty("currentIndex", saved_index)
                        QtWidgets.QApplication.processEvents()
                    return rendered

                mw = Gui.getMainWindow()
                assert Gui.activeShell() == "Modern", Gui.activeShell()
                assert mw.findChild(QtWidgets.QWidget, "ModernShellStub") is None
                assert mw.findChild(QtWidgets.QWidget, "ModernRibbonWidget") is not None

                workbenches = sorted(Gui.listWorkbenches().keys())
                missing_by_wb = {}
                missing_in_ribbon = {}

                for wb_name in workbenches:
                    modal_guard(250)
                    cur = Gui.activeWorkbench()
                    if cur is None or cur.name() != wb_name:
                        Gui.activateWorkbench(wb_name)
                    pump(40)

                    model = Gui.Shell.dumpModel()
                    classic_cmds = collect_classic_reachable_toolbar_commands(mw)
                    modern_cmds = collect_modern_reachable_commands(mw, model)
                    diff = sorted(classic_cmds - modern_cmds)
                    if diff:
                        missing_by_wb[wb_name] = diff

                    visible_projected = set(model["quickAccess"])
                    if model.get("hasWorkbenchSelector"):
                        visible_projected.add("Std_Workbench")
                    if model.get("hasWhatsThis"):
                        visible_projected.add("Std_WhatsThis")
                    for tab in model["tabs"]:
                        for panel in tab["panels"]:
                            visible_projected.update(panel["commands"])

                    rendered = collect_rendered_ribbon_commands(mw)
                    ui_diff = sorted(visible_projected - rendered)
                    if ui_diff:
                        missing_in_ribbon[wb_name] = ui_diff

                # Sketcher edit mode check (contextual tabs T4 + full coverage)
                doc = App.newDocument("ShellCovSketchDoc")
                if Gui.activeWorkbench().name() != "SketcherWorkbench":
                    Gui.activateWorkbench("SketcherWorkbench")
                pump(40)
                before_model = Gui.Shell.dumpModel()
                before_ctx = [t["id"] for t in before_model["tabs"] if t["contextual"]]

                sketch = doc.addObject("Sketcher::SketchObject", "Sketch")
                doc.recompute()
                pump(30)
                Gui.activeDocument().setEdit(sketch.Name)
                pump(80)

                edit_model = Gui.Shell.dumpModel()
                edit_ctx = [t["id"] for t in edit_model["tabs"] if t["contextual"]]
                edit_classic = collect_classic_reachable_toolbar_commands(mw)
                edit_modern = collect_modern_reachable_commands(mw, edit_model)
                edit_missing = sorted(edit_classic - edit_modern)

                seen_non_ctx = False
                ctx_order_ok = True
                for tab in edit_model["tabs"]:
                    if tab["contextual"]:
                        if seen_non_ctx:
                            ctx_order_ok = False
                    else:
                        seen_non_ctx = True

                Gui.activeDocument().resetEdit()
                pump(60)
                if Gui.Control.activeDialog():
                    Gui.Control.closeDialog()
                    pump(40)
                after_model = Gui.Shell.dumpModel()
                after_ctx = [t["id"] for t in after_model["tabs"] if t["contextual"]]

                App.closeDocument(doc.Name)
                pump(40)

                fc_action_widget = mw.findChild(QtWidgets.QWidget, "_fc_action_widget_")

                Path(os.environ["FC_SHELL_RESULT_JSON"]).write_text(
                    json.dumps({
                        "workbenchCount": len(workbenches),
                        "missingByWb": missing_by_wb,
                        "missingInRibbon": missing_in_ribbon,
                        "beforeCtx": before_ctx,
                        "editCtx": edit_ctx,
                        "afterCtx": after_ctx,
                        "editMissing": edit_missing,
                        "ctxOrderOk": ctx_order_ok,
                        "menuBarNonEmpty": len(mw.menuBar().actions()) > 0,
                        "actionWidgetExists": fc_action_widget is not None and len(fc_action_widget.actions()) > 0,
                    }),
                    encoding="utf-8",
                )
                mw.close()
                pump(40)
                """,
            )

            self.assertEqual(
                proc.returncode,
                0,
                f"Modern coverage child session failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
            )
            self.assertIsNotNone(result)
            self.assertGreaterEqual(result["workbenchCount"], 15)
            self.assertEqual(result["missingByWb"], {})
            self.assertEqual(result["missingInRibbon"], {})
            self.assertEqual(result["beforeCtx"], [])
            self.assertGreater(len(result["editCtx"]), 0)
            self.assertEqual(result["afterCtx"], [])
            self.assertEqual(result["editMissing"], [])
            self.assertTrue(result["ctxOrderOk"])
            self.assertTrue(result["menuBarNonEmpty"])
            self.assertTrue(result["actionWidgetExists"])

    def testRuntimeObservationCoalescingFallbacksAndActionSubclasses(self):
        with tempfile.TemporaryDirectory(prefix="fc_shell_obs_") as tmp:
            home = Path(tmp)
            cfg = home / "user.cfg"

            proc, result = _run_modern_session(
                home,
                cfg,
                """
                import json, os
                from pathlib import Path
                import FreeCAD as App
                import FreeCADGui as Gui
                from PySide import QtCore, QtGui, QtWidgets

                App.TestEnvironment = True

                def pump(ms=40):
                    QtWidgets.QApplication.processEvents()
                    Gui.updateGui()
                    if ms > 0:
                        loop = QtCore.QEventLoop()
                        QtCore.QTimer.singleShot(ms, loop.quit)
                        loop.exec()
                    QtWidgets.QApplication.processEvents()

                def select_tab_by_id(tab_bar, target_id):
                    model = Gui.Shell.dumpModel()
                    ids = [t["id"] for t in model["tabs"]]
                    assert target_id in ids, (target_id, ids)
                    tab_bar.setProperty("currentIndex", ids.index(target_id))
                    QtWidgets.QApplication.processEvents()

                mw = Gui.getMainWindow()
                Gui.activateWorkbench("PartWorkbench")
                pump(50)

                tab_bar = mw.findChild(QtWidgets.QWidget, "ModernRibbonTabBar")
                assert tab_bar is not None

                base_model = Gui.Shell.dumpModel()
                count_before = base_model["diagnostics"]["rebuildCount"]

                solids_bar = mw.findChild(QtWidgets.QToolBar, "Solids")
                assert solids_bar is not None

                # 1. Multiple mutations in one turn coalesce into a single queued rebuild,
                #    and a foreign plain QAction is preserved as the same QAction in ShellPanel:Solids.
                foreign_act = QtGui.QAction("AddonForeignAction", solids_bar)
                solids_bar.addAction(foreign_act)
                solids_bar.setWindowTitle("Part Custom Solids")
                pump(40)

                after_foreign = Gui.Shell.dumpModel()
                coalesced_delta = after_foreign["diagnostics"]["rebuildCount"] - count_before
                solids_tabs = [t for t in after_foreign["tabs"] if t["id"] == "wb:Solids"]
                assert len(solids_tabs) == 1, after_foreign["tabs"]
                stripped_title = solids_tabs[0]["title"]
                foreign_items = [
                    it
                    for p in solids_tabs[0]["panels"]
                    for it in p["items"]
                    if it["kind"] == "foreignAction" and it["text"] == "AddonForeignAction"
                ]

                select_tab_by_id(tab_bar, "wb:Solids")
                panel_solids = mw.findChild(QtWidgets.QToolBar, "ShellPanel:Solids")
                same_qaction_in_panel = panel_solids is not None and (foreign_act in panel_solids.actions())

                solids_bar.removeAction(foreign_act)
                solids_bar.setWindowTitle("Solids")
                pump(40)

                # 2. Adding a widget-only action causes the toolbar to fall back to classic display (G6).
                combo = QtWidgets.QComboBox()
                widget_act = solids_bar.addWidget(combo)
                pump(40)

                fb_model = Gui.Shell.dumpModel()
                in_fallback = "Solids" in fb_model["fallbackToolbars"]
                logged_fallback = "Solids" in fb_model["diagnostics"]["widgetFallbackToolbars"]
                unparked_classic = not solids_bar.isHidden()

                solids_bar.removeAction(widget_act)
                pump(40)
                restored_model = Gui.Shell.dumpModel()
                reparked_after_remove = solids_bar.isHidden() and ("Solids" not in restored_model["fallbackToolbars"])

                # 3. Direct show() on a parked toolbar stays visible classic-style and logs diagnostics.
                boolean_bar = mw.findChild(QtWidgets.QToolBar, "Boolean Tools")
                assert boolean_bar is not None and boolean_bar.isHidden()
                boolean_bar.show()
                pump(30)
                solids_bar.setWindowTitle("Solids Verify")
                pump(30)
                solids_bar.setWindowTitle("Solids")
                pump(30)
                direct_model = Gui.Shell.dumpModel()
                logged_direct_show = "Boolean Tools" in direct_model["diagnostics"]["directShowToolbars"]
                direct_still_visible = not boolean_bar.isHidden()

                # 4. Q1 check: Sketcher QWidgetAction popups added via CommandManager::addTo
                #    to RibbonPanel (ShellPanel:Visual Helpers) across panel rebuilds.
                class Q1Manipulator:
                    def modifyToolBars(self):
                        return [
                            {"append": "Sketcher_Grid", "toolBar": "Visual Helpers"},
                            {"append": "Sketcher_Snap", "toolBar": "Visual Helpers"},
                            {"append": "Sketcher_RenderingOrder", "toolBar": "Visual Helpers"},
                        ]

                manip = Q1Manipulator()
                Gui.addWorkbenchManipulator(manip)
                doc = App.newDocument("Q1SketchDoc")
                Gui.activateWorkbench("SketcherWorkbench")
                pump(50)

                sketch = doc.addObject("Sketcher::SketchObject", "Sketch")
                doc.recompute()
                Gui.activeDocument().setEdit(sketch.Name)
                pump(80)

                def exercise_q1_panel_menus():
                    select_tab_by_id(tab_bar, "ctx:Visual Helpers")
                    q1_panels = [
                        p for p in mw.findChildren(QtWidgets.QToolBar)
                        if p.objectName().startswith("ShellPanel:Visual Helpers")
                    ]
                    assert len(q1_panels) >= 1
                    popped = 0
                    for q1_panel in q1_panels:
                        for btn in q1_panel.findChildren(QtWidgets.QToolButton):
                            menu = btn.menu()
                            if menu is not None:
                                menu.aboutToShow.emit()
                                menu.popup(QtCore.QPoint(0, 0))
                                pump(10)
                                menu.hide()
                                popped += 1
                    assert popped >= 3, popped

                exercise_q1_panel_menus()
                q1_parked = mw.findChild(QtWidgets.QToolBar, "Visual Helpers")
                assert q1_parked is not None
                extra_act = QtGui.QAction("ForcePanelRebuild", q1_parked)
                q1_parked.addAction(extra_act)
                pump(50)
                exercise_q1_panel_menus()
                q1_parked.removeAction(extra_act)
                Gui.updateLocale()
                pump(30)

                Gui.removeWorkbenchManipulator(manip)

                doc.openTransaction("TestUndoChanged")
                doc.addObject("App::FeaturePython", "Dummy")
                doc.commitTransaction()
                pump(30)

                Gui.activeDocument().resetEdit()
                pump(40)
                if Gui.Control.activeDialog():
                    Gui.Control.closeDialog()
                    pump(30)
                App.closeDocument(doc.Name)
                pump(30)

                Path(os.environ["FC_SHELL_RESULT_JSON"]).write_text(
                    json.dumps({
                        "coalescedDelta": coalesced_delta,
                        "strippedTitle": stripped_title,
                        "foreignItemCount": len(foreign_items),
                        "sameQActionInPanel": same_qaction_in_panel,
                        "inFallback": in_fallback,
                        "loggedFallback": logged_fallback,
                        "unparkedClassic": unparked_classic,
                        "reparkedAfterRemove": reparked_after_remove,
                        "loggedDirectShow": logged_direct_show,
                        "directStillVisible": direct_still_visible,
                        "q1Completed": True,
                    }),
                    encoding="utf-8",
                )
                mw.close()
                pump(40)
                """,
            )

            self.assertEqual(
                proc.returncode,
                0,
                f"Modern observation/fallback child session failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
            )
            self.assertIsNotNone(result)
            self.assertEqual(result["coalescedDelta"], 1)
            self.assertEqual(result["strippedTitle"], "Custom Solids")
            self.assertEqual(result["foreignItemCount"], 1)
            self.assertTrue(result["sameQActionInPanel"])
            self.assertTrue(result["inFallback"])
            self.assertTrue(result["loggedFallback"])
            self.assertTrue(result["unparkedClassic"])
            self.assertTrue(result["reparkedAfterRemove"])
            self.assertTrue(result["loggedDirectShow"])
            self.assertTrue(result["directStillVisible"])
            self.assertTrue(result["q1Completed"])

    def testRibbonUiLazyTabsLruCollapsePanelMenuAndWorkbenchPicker(self):
        with tempfile.TemporaryDirectory(prefix="fc_shell_ribbon_") as tmp:
            home = Path(tmp)
            cfg = home / "user.cfg"

            proc, result = _run_modern_session(
                home,
                cfg,
                """
                import json, os, sys
                from pathlib import Path
                import FreeCAD as App
                import FreeCADGui as Gui
                from PySide import QtCore, QtGui, QtWidgets

                App.TestEnvironment = True

                def pump(ms=40):
                    QtWidgets.QApplication.processEvents()
                    Gui.updateGui()
                    if ms > 0:
                        loop = QtCore.QEventLoop()
                        QtCore.QTimer.singleShot(ms, loop.quit)
                        loop.exec()
                    QtWidgets.QApplication.processEvents()

                mw = Gui.getMainWindow()
                mw.resize(1500, 900)
                mw.show()
                pump(50)

                host = mw.findChild(QtWidgets.QToolBar, "ModernShellHost")
                ribbon = mw.findChild(QtWidgets.QWidget, "ModernRibbonWidget")
                tab_bar = mw.findChild(QtWidgets.QWidget, "ModernRibbonTabBar")
                picker = mw.findChild(QtWidgets.QAbstractButton, "ModernWorkbenchButton")
                assert host is not None and ribbon is not None and tab_bar is not None and picker is not None

                # 1. Lazy tab building: activating PartDesign materializes only the selected tab.
                Gui.activateWorkbench("PartDesignWorkbench")
                pump(60)

                pd_tab_count = tab_bar.property("count")
                assert pd_tab_count >= 3, pd_tab_count
                lazy_initial_materialized = ribbon.property("materializedTabCount")

                # Select tab 1 -> materializes tab 1 on demand.
                tab_bar.setProperty("currentIndex", 1)
                pump(30)
                lazy_after_second_tab = ribbon.property("materializedTabCount")

                # Capture a live QToolButton pointer inside tab 1 to verify diff-apply & 3-WB LRU reuse.
                active_page = ribbon.findChild(QtWidgets.QWidget, "ModernRibbonTabPage:wb:Part Design Modeling Features")
                assert active_page is not None
                pd_panels_before = [
                    p for p in active_page.findChildren(QtWidgets.QToolBar)
                    if p.objectName().startswith("ShellPanel:")
                ]
                assert len(pd_panels_before) >= 1
                pd_first_panel = pd_panels_before[0]
                pd_first_btn = pd_first_panel.findChildren(QtWidgets.QToolButton)[0]

                # 2. Captionless tool groups (no footer dropdown button and no group name band under tools),
                #    while collapsed overflow menu still expands ActionGroup sub-commands.
                no_footer_dropdown_buttons = (
                    len(host.findChildren(QtWidgets.QAbstractButton, "ModernRibbonPanelLabel")) == 0
                )
                tab_bar.setProperty("currentIndex", 0)
                pump(30)
                helper_panel = mw.findChild(QtWidgets.QToolBar, "ShellPanel:Part Design Helper Features")
                assert helper_panel is not None
                helper_visible_btns = [
                    b for b in helper_panel.findChildren(QtWidgets.QToolButton) if b.isVisible()
                ]
                assert len(helper_visible_btns) >= 1
                bottom_gap = helper_panel.height() - max(
                    b.geometry().bottom() + 1 for b in helper_visible_btns
                )
                no_group_label_band_under_tools = (0 <= bottom_gap <= 5)
                helper_direct_count = len([a for a in helper_panel.actions() if not a.isSeparator()])
                QtCore.QMetaObject.invokeMethod(helper_panel, "openPanelMenu")
                pump(30)
                panel_menu_open = helper_panel.property("panelMenuOpen")
                open_menu = helper_panel.findChild(QtWidgets.QMenu)
                panel_menu_action_count = (
                    len([a for a in open_menu.actions() if not a.isSeparator()])
                    if open_menu is not None
                    else 0
                )
                QtCore.QMetaObject.invokeMethod(helper_panel, "closePanelMenu")
                pump(20)

                # 2b. Persistent What's This? panel across all tabs when workbench has Std_WhatsThis,
                #     plus switching tabs while QWhatsThis.inWhatsThisMode() stays active!
                whats_this_panel = ribbon.findChild(QtWidgets.QToolBar, "ShellPanel:Help")
                assert whats_this_panel is not None
                whats_this_visible_all_tabs = True
                for idx in range(pd_tab_count):
                    tab_bar.setProperty("currentIndex", idx)
                    QtWidgets.QApplication.processEvents()
                    if not whats_this_panel.isVisible():
                        whats_this_visible_all_tabs = False

                tab_bar.setProperty("currentIndex", 0)
                pump(20)
                QtWidgets.QWhatsThis.enterWhatsThisMode()
                pump(10)
                assert QtWidgets.QWhatsThis.inWhatsThisMode()
                # Click tab 1 ("Modeling Features") on RibbonTabBar while in WhatsThisMode
                click_pos = QtCore.QPointF(160.0, tab_bar.height() * 0.5)
                global_pos = QtCore.QPointF(tab_bar.mapToGlobal(click_pos.toPoint()))
                QtWidgets.QApplication.sendEvent(
                    tab_bar,
                    QtGui.QMouseEvent(
                        QtCore.QEvent.MouseButtonPress,
                        click_pos,
                        global_pos,
                        QtCore.Qt.LeftButton,
                        QtCore.Qt.LeftButton,
                        QtCore.Qt.NoModifier,
                    ),
                )
                QtWidgets.QApplication.sendEvent(
                    tab_bar,
                    QtGui.QMouseEvent(
                        QtCore.QEvent.MouseButtonRelease,
                        click_pos,
                        global_pos,
                        QtCore.Qt.LeftButton,
                        QtCore.Qt.NoButton,
                        QtCore.Qt.NoModifier,
                    ),
                )
                pump(20)
                tab_switched_in_whats_this = (tab_bar.property("currentIndex") == 1)
                still_in_whats_this_after_tab_click = QtWidgets.QWhatsThis.inWhatsThisMode()
                QtWidgets.QWhatsThis.leaveWhatsThisMode()
                pump(10)

                # Switch back to tab 1 before testing 3-workbench LRU reuse.
                tab_bar.setProperty("currentIndex", 1)
                pump(20)

                # 3. No per-widget stylesheets anywhere inside ModernShellHost (Spec §8 rule 8).
                non_empty_stylesheets = [
                    w.objectName() or w.metaObject().className()
                    for w in [host] + host.findChildren(QtWidgets.QWidget)
                    if w.styleSheet()
                ]

                # 4. Narrow-window progressive collapse (Large=0 -> Small=1 / IconOnly=2 -> Collapsed=3).
                wide_modes = [p.property("displayModeInt") for p in pd_panels_before]
                mw.resize(460, 700)
                pump(50)
                narrow_modes = [p.property("displayModeInt") for p in pd_panels_before]
                mw.resize(1500, 900)
                pump(50)
                restored_modes = [p.property("displayModeInt") for p in pd_panels_before]

                # 5. 3-Workbench LRU widget reuse (Spec §8 rule 6):
                #    Visit PartDesign -> Sketcher -> Part -> PartDesign (3 WBs: cache hit, exact widget reused!)
                Gui.activateWorkbench("SketcherWorkbench")
                pump(50)
                Gui.activateWorkbench("PartWorkbench")
                pump(50)
                cached_count_at_3 = ribbon.property("cachedWorkbenchCount")
                Gui.activateWorkbench("PartDesignWorkbench")
                pump(50)
                pd_selected_restored = tab_bar.property("currentIndex")
                lru_panel_reused = (
                    pd_first_panel in active_page.findChildren(QtWidgets.QToolBar)
                    and pd_first_btn in pd_first_panel.findChildren(QtWidgets.QToolButton)
                )

                # Visiting a 4th workbench (SurfaceWorkbench) keeps cache capped at 3 and evicts Sketcher.
                Gui.activateWorkbench("SurfaceWorkbench")
                pump(50)
                cached_count_after_4 = ribbon.property("cachedWorkbenchCount")

                # Activating NoneWorkbench (which lacks Std_WhatsThis) hides ShellPanel:Help!
                Gui.activateWorkbench("NoneWorkbench")
                pump(40)
                whats_this_hidden_when_absent = whats_this_panel.isHidden()
                Gui.activateWorkbench("SurfaceWorkbench")
                pump(40)

                # 6. WorkbenchPicker popup (Inspiration 3): pixel scrolling, cached tabs, unloaded WB no-load, keyboard + filter.
                was_fem_loaded = "FemGui" in sys.modules
                QtCore.QMetaObject.invokeMethod(picker, "openPopup")
                pump(40)
                popup_visible_on_open = picker.property("popupVisible")
                popup = picker.findChild(QtWidgets.QFrame, "ModernWorkbenchPopup")
                filter_edit = popup.findChild(QtWidgets.QLineEdit, "ModernWorkbenchFilter")
                list_area = popup.findChild(QtWidgets.QAbstractScrollArea, "ModernWorkbenchList")
                assert popup is not None and filter_edit is not None and list_area is not None
                fem_loaded_by_open = ("FemGui" in sys.modules) and not was_fem_loaded

                # Verify fine-grained pixel scrollbar range & sub-row pixel scrolling (no 70px item quantization)
                vbar = list_area.verticalScrollBar()
                pixel_scroll_max = vbar.maximum()
                vbar.setValue(0)
                QtWidgets.QApplication.sendEvent(
                    list_area.viewport(),
                    QtGui.QWheelEvent(
                        QtCore.QPointF(80.0, 80.0),
                        QtCore.QPointF(list_area.viewport().mapToGlobal(QtCore.QPoint(80, 80))),
                        QtCore.QPoint(0, -13),
                        QtCore.QPoint(0, -26),
                        QtCore.Qt.NoButton,
                        QtCore.Qt.NoModifier,
                        QtCore.Qt.ScrollUpdate,
                        False,
                    ),
                )
                pump(10)
                pixel_scroll_delta = vbar.value()

                # Cached tab names recorded for PartDesignWorkbench under Shells/Modern/UI/CachedTabs
                cached_grp = App.ParamGet("User parameter:BaseApp/Preferences/Shells/Modern/UI/CachedTabs")
                pd_cached_raw = cached_grp.GetString("PartDesignWorkbench", "")

                # Type-to-filter for "Part" and activate
                filter_edit.setText("Part Design")
                pump(30)
                QtCore.QMetaObject.invokeMethod(picker, "activateHighlightedWorkbench")

                # Re-open to test key navigation (Down + Escape) directly via QKeyEvent
                QtCore.QMetaObject.invokeMethod(picker, "openPopup")
                pump(30)
                filter_edit.setText("Part")
                pump(20)
                QtWidgets.QApplication.sendEvent(
                    filter_edit,
                    QtGui.QKeyEvent(QtCore.QEvent.KeyPress, QtCore.Qt.Key_Down, QtCore.Qt.NoModifier),
                )
                QtWidgets.QApplication.sendEvent(
                    filter_edit,
                    QtGui.QKeyEvent(QtCore.QEvent.KeyPress, QtCore.Qt.Key_Escape, QtCore.Qt.NoModifier),
                )
                pump(20)
                popup_closed_on_esc = not picker.property("popupVisible")

                # Re-open, filter to "Sketcher", and press Enter to switch workbench!
                QtCore.QMetaObject.invokeMethod(picker, "openPopup")
                pump(30)
                filter_edit.setText("Sketcher")
                pump(20)
                QtWidgets.QApplication.sendEvent(
                    filter_edit,
                    QtGui.QKeyEvent(QtCore.QEvent.KeyPress, QtCore.Qt.Key_Return, QtCore.Qt.NoModifier),
                )
                pump(60)
                activated_by_enter = Gui.activeWorkbench().name()

                Path(os.environ["FC_SHELL_RESULT_JSON"]).write_text(
                    json.dumps({
                        "lazyInitialMaterialized": lazy_initial_materialized,
                        "lazyAfterSecondTab": lazy_after_second_tab,
                        "noFooterDropdownButtons": no_footer_dropdown_buttons,
                        "noGroupLabelBandUnderTools": no_group_label_band_under_tools,
                        "helperDirectCount": helper_direct_count,
                        "panelMenuOpen": panel_menu_open,
                        "panelMenuActionCount": panel_menu_action_count,
                        "whatsThisVisibleAllTabs": whats_this_visible_all_tabs,
                        "whatsThisHiddenWhenAbsent": whats_this_hidden_when_absent,
                        "tabSwitchedInWhatsThis": tab_switched_in_whats_this,
                        "stillInWhatsThisAfterTabClick": still_in_whats_this_after_tab_click,
                        "nonEmptyStylesheets": non_empty_stylesheets,
                        "wideModes": wide_modes,
                        "narrowModes": narrow_modes,
                        "restoredModes": restored_modes,
                        "cachedCountAt3": cached_count_at_3,
                        "cachedCountAfter4": cached_count_after_4,
                        "pdSelectedRestored": pd_selected_restored,
                        "lruPanelReused": lru_panel_reused,
                        "popupVisibleOnOpen": popup_visible_on_open,
                        "pixelScrollMax": pixel_scroll_max,
                        "pixelScrollDelta": pixel_scroll_delta,
                        "femLoadedByOpen": fem_loaded_by_open,
                        "pdCachedHasTabs": len(pd_cached_raw.splitlines()) >= 3,
                        "popupClosedOnEsc": popup_closed_on_esc,
                        "activatedByEnter": activated_by_enter,
                    }),
                    encoding="utf-8",
                )
                mw.close()
                pump(40)
                """,
            )

            self.assertEqual(
                proc.returncode,
                0,
                f"Modern Ribbon UI child session failed:\nSTDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}",
            )
            self.assertIsNotNone(result)
            self.assertEqual(result["lazyInitialMaterialized"], 1)
            self.assertEqual(result["lazyAfterSecondTab"], 2)
            self.assertTrue(result["noFooterDropdownButtons"])
            self.assertTrue(result["noGroupLabelBandUnderTools"])
            self.assertTrue(result["panelMenuOpen"])
            self.assertGreater(result["panelMenuActionCount"], result["helperDirectCount"])
            self.assertTrue(result["whatsThisVisibleAllTabs"])
            self.assertTrue(result["whatsThisHiddenWhenAbsent"])
            self.assertTrue(result["tabSwitchedInWhatsThis"])
            self.assertTrue(result["stillInWhatsThisAfterTabClick"])
            self.assertEqual(result["nonEmptyStylesheets"], [])
            self.assertTrue(all(m == 0 for m in result["wideModes"]))
            self.assertTrue(any(m > 0 for m in result["narrowModes"]))
            self.assertGreaterEqual(result["narrowModes"][-1], result["narrowModes"][0])
            self.assertEqual(result["restoredModes"], result["wideModes"])
            self.assertEqual(result["cachedCountAt3"], 3)
            self.assertEqual(result["cachedCountAfter4"], 3)
            self.assertEqual(result["pdSelectedRestored"], 1)
            self.assertTrue(result["lruPanelReused"])
            self.assertTrue(result["popupVisibleOnOpen"])
            self.assertGreater(result["pixelScrollMax"], 100)
            self.assertEqual(result["pixelScrollDelta"], 13)
            self.assertFalse(result["femLoadedByOpen"])
            self.assertTrue(result["pdCachedHasTabs"])
            self.assertTrue(result["popupClosedOnEsc"])
            self.assertEqual(result["activatedByEnter"], "SketcherWorkbench")
