# SPDX-License-Identifier: LGPL-2.1-or-later

"""Typed public signatures for the ``FreeCADGui.Shell`` helper module.

This source-adjacent stub file carries the user-interface shell projection
inspection and hint-registration helpers exposed by the GUI layer.
"""

from typing import Any

from Base.Metadata import module

module(
    Name="Shell",
    Namespace="Gui",
    Include="Shell/ShellPy.h",
    Runtime="ExtensionModule",
    ModuleClass="ShellPyModule",
)

def dumpModel() -> dict[str, Any]:
    """Return a dictionary snapshot of the active UI shell projection model."""
