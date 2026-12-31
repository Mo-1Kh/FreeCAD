// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <Base/Exception.h>
#include <Base/Interpreter.h>
#include <CXX/Objects.hxx>

#include "Application.h"
#include "MainWindow.h"
#include "Shell/Modern/ModernPresenter.h"
#include "Shell/Modern/ShellModel.h"
#include "Shell/ShellManager.h"
#include "Shell/ShellPy.h"
#include "ShellModulePy.h"
#include "ToolBarManager.h"

using namespace Gui;

namespace
{

Py::List toPyStringList(const std::vector<QString>& values)
{
    Py::List list;
    for (const QString& val : values) {
        list.append(Py::String(val.toStdString()));
    }
    return list;
}

Py::Dict serializeShellModel(const ShellModel& model, const ModernShellDiagnostics& diagnostics)
{
    Py::Dict root;
    root.setItem("activeShell", Py::String(ShellManager::instance()->activeShellId()));
    root.setItem("workbenchName", Py::String(model.workbenchName.toStdString()));
    root.setItem("workbenchTitle", Py::String(model.workbenchTitle.toStdString()));
    root.setItem("hasWorkbenchSelector", Py::Boolean(model.hasWorkbenchSelector));
    root.setItem("hasWhatsThis", Py::Boolean(model.hasWhatsThis));
    root.setItem("whatsThisLabel", Py::String(model.whatsThisLabel.toStdString()));
    root.setItem("quickAccess", toPyStringList(model.quickAccessCommands));

    Py::List tabsList;
    for (const TabModel& tab : model.tabs) {
        Py::Dict tabDict;
        tabDict.setItem("id", Py::String(tab.id.toStdString()));
        tabDict.setItem("title", Py::String(tab.title.toStdString()));
        tabDict.setItem("contextual", Py::Boolean(tab.isContextual));
        tabDict.setItem("shared", Py::Boolean(tab.isShared));
        tabDict.setItem("sourceToolbars", toPyStringList(tab.sourceToolbars));

        Py::List panelsList;
        for (const PanelModel& panel : tab.panels) {
            Py::Dict panelDict;
            panelDict.setItem("label", Py::String(panel.label.toStdString()));
            panelDict.setItem("sourceToolbar", Py::String(panel.sourceToolbar.toStdString()));
            panelDict.setItem("commands", toPyStringList(panel.commands));

            Py::List itemsList;
            for (const PanelItem& item : panel.items) {
                Py::Dict itemDict;
                itemDict.setItem(
                    "kind",
                    Py::String(item.kind == PanelItem::Kind::Command ? "command" : "foreignAction")
                );
                itemDict.setItem("command", Py::String(item.commandName.toStdString()));
                itemDict.setItem("text", Py::String(item.actionText.toStdString()));
                itemDict.setItem("sourceToolbar", Py::String(item.sourceToolbar.toStdString()));
                itemsList.append(itemDict);
            }
            panelDict.setItem("items", itemsList);
            panelsList.append(panelDict);
        }

        tabDict.setItem("panels", panelsList);
        tabsList.append(tabDict);
    }
    root.setItem("tabs", tabsList);

    Py::List hiddenList;
    for (const HiddenToolbarModel& hidden : model.hiddenToolbars) {
        Py::Dict hiddenDict;
        hiddenDict.setItem("name", Py::String(hidden.name.toStdString()));
        hiddenDict.setItem("title", Py::String(hidden.title.toStdString()));
        hiddenDict.setItem("standard", Py::Boolean(hidden.isStandard));
        hiddenDict.setItem("contextual", Py::Boolean(hidden.isContextual));
        hiddenDict.setItem("commands", toPyStringList(hidden.commands));
        hiddenList.append(hiddenDict);
    }
    root.setItem("hiddenToolbars", hiddenList);
    root.setItem("fallbackToolbars", toPyStringList(model.fallbackToolbars));

    Py::Dict diagDict;
    diagDict.setItem("rebuildCount", Py::Long(diagnostics.rebuildCount));
    diagDict.setItem("widgetFallbackToolbars", toPyStringList(diagnostics.widgetFallbackToolbars));
    diagDict.setItem("directShowToolbars", toPyStringList(diagnostics.directShowToolbars));
    root.setItem("diagnostics", diagDict);

    return root;
}

}  // namespace

ShellPyModule::ShellPyModule()
    : Py::ExtensionModule<ShellPyModule>("Shell")
{
    ShellModulePy::initialize(*this);
}

Py::Object ShellPyModule::dumpModel(const Py::Tuple& args)
{
    if (args.size() != 0) {
        throw Py::TypeError("dumpModel() takes no arguments");
    }

    try {
        Gui::requireMainThread("FreeCADGui.Shell.dumpModel");
    }
    catch (const Base::Exception& e) {
        throw Py::RuntimeError(e.what());
    }

    if (auto* modern
        = dynamic_cast<ModernToolBarPresenter*>(ToolBarManager::getInstance()->presenter())) {
        modern->ensureModelUpToDate();
        return serializeShellModel(modern->currentModel(), modern->diagnostics());
    }

    const ShellModel model = ModernToolBarPresenter::buildLiveModel(getMainWindow());
    const ModernShellDiagnostics emptyDiagnostics;
    return serializeShellModel(model, emptyDiagnostics);
}
