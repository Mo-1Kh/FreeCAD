// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <set>
#include <unordered_map>
#include <vector>

#include <QString>

#include <FCGlobal.h>

#include "Shell/Modern/ShellModel.h"
#include "Shell/ToolbarSnapshot.h"

namespace Gui
{

struct MenuNodeSnapshot
{
    QString title;
    std::vector<QString> commands;
    std::vector<MenuNodeSnapshot> submenus;
};

struct CommandInfoSnapshot
{
    QString menuText;
    bool isGroupCommand = false;
    std::vector<QString> childCommands;
};

struct ShellModelBuildInput
{
    QString workbenchName;
    QString workbenchTitle;
    std::vector<ToolbarSnapshot> toolbars;
    std::set<QString> standardToolbarNames;
    std::vector<MenuNodeSnapshot> menus;
    std::unordered_map<QString, CommandInfoSnapshot> commandInfos;
    QString viewSharedTabTitle = QStringLiteral("View");
    QString toolsSharedTabTitle = QStringLiteral("Tools");
    int tinyTabMaxCommands = ShellModel::DefaultTinyTabMaxCommands;
};

/**
 * Pure projection engine that derives a ShellModel from live toolbar and menu snapshots
 * using deterministic rules T0-T5 and widget-fallback classification.
 */
class GuiExport ShellModelBuilder
{
public:
    static ShellModel build(const ShellModelBuildInput& input);

    static QString cleanMenuTitle(const QString& title);
    static QString stripWorkbenchPrefix(const QString& toolbarTitle, const QString& workbenchTitle);
};

}  // namespace Gui
