// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <vector>

#include <QString>

#include <FCGlobal.h>

namespace Gui
{

struct PanelItem
{
    enum class Kind
    {
        Command,
        ForeignAction,
    };

    Kind kind = Kind::Command;
    QString commandName;
    QString sourceToolbar;
    int actionIndex = -1;
    QString actionText;

    bool operator==(const PanelItem&) const = default;
};

struct PanelModel
{
    QString label;
    QString sourceToolbar;
    std::vector<QString> commands;
    std::vector<PanelItem> items;

    bool operator==(const PanelModel&) const = default;
};

struct TabModel
{
    QString id;
    QString title;
    std::vector<PanelModel> panels;
    std::vector<QString> sourceToolbars;
    bool isContextual = false;
    bool isShared = false;

    bool operator==(const TabModel&) const = default;
};

struct HiddenToolbarModel
{
    QString name;
    QString title;
    bool isStandard = false;
    bool isContextual = false;
    std::vector<QString> commands;

    bool operator==(const HiddenToolbarModel&) const = default;
};

struct ShellModel
{
    static constexpr int DefaultTinyTabMaxCommands = 2;

    QString workbenchName;
    QString workbenchTitle;
    bool hasWorkbenchSelector = false;
    bool hasWhatsThis = false;
    QString whatsThisLabel;
    std::vector<QString> quickAccessCommands;
    std::vector<TabModel> tabs;
    std::vector<HiddenToolbarModel> hiddenToolbars;
    std::vector<QString> fallbackToolbars;

    bool operator==(const ShellModel&) const = default;
};

using WorkbenchModel = ShellModel;

}  // namespace Gui
