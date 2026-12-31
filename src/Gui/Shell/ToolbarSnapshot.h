// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <vector>

#include <QString>

#include <FCGlobal.h>
#include "ToolBarManager.h"

namespace Gui
{

struct ToolbarEntrySnapshot
{
    enum class Kind
    {
        Command,
        Separator,
        ForeignAction,
        ForeignWidget,
    };

    Kind kind = Kind::Command;
    QString commandName;
    QString actionText;
    int actionIndex = -1;
};

struct ToolbarSnapshot
{
    QString name;
    QString title;
    ToolBarItem::DefaultVisibility policy = ToolBarItem::DefaultVisibility::Visible;
    bool available = false;
    bool visible = false;
    std::vector<ToolbarEntrySnapshot> entries;
};

}  // namespace Gui
