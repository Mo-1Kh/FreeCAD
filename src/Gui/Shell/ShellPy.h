// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <CXX/Extensions.hxx>
#include <FCGlobal.h>

namespace Gui
{

class GuiExport ShellPyModule: public Py::ExtensionModule<ShellPyModule>
{
    friend class ShellModulePy;

public:
    ShellPyModule();
    ~ShellPyModule() override = default;

private:
    Py::Object dumpModel(const Py::Tuple& args);
};

}  // namespace Gui
