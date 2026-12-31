// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <algorithm>
#include <cstddef>
#include <unordered_set>
#include <utility>

#include "Shell/Modern/ShellModelBuilder.h"

namespace Gui
{

namespace
{

struct IndexedMenuNode
{
    QString cleanTitle;
    int depth = 0;
    int order = 0;
    std::unordered_set<QString> allCommands;
};

bool isPrefixSeparator(QChar ch)
{
    return ch.isSpace() || ch == u'-' || ch == u':' || ch == u'/' || ch == QChar(0x2013)
        || ch == QChar(0x2014);
}

std::unordered_set<QString> indexMenusRecursive(
    const MenuNodeSnapshot& node,
    int depth,
    int& nextOrder,
    std::vector<IndexedMenuNode>& out
)
{
    const int myOrder = nextOrder++;
    std::unordered_set<QString> commands;
    for (const QString& cmd : node.commands) {
        if (!cmd.isEmpty()) {
            commands.insert(cmd);
        }
    }

    for (const MenuNodeSnapshot& child : node.submenus) {
        std::unordered_set<QString> childCommands
            = indexMenusRecursive(child, depth + 1, nextOrder, out);
        commands.insert(childCommands.begin(), childCommands.end());
    }

    const QString cleaned = ShellModelBuilder::cleanMenuTitle(node.title);
    if (!cleaned.isEmpty() && !commands.empty()) {
        IndexedMenuNode indexed;
        indexed.cleanTitle = cleaned;
        indexed.depth = depth;
        indexed.order = myOrder;
        indexed.allCommands = commands;
        out.push_back(std::move(indexed));
    }

    return commands;
}

std::vector<IndexedMenuNode> buildMenuIndex(const std::vector<MenuNodeSnapshot>& menus)
{
    std::vector<IndexedMenuNode> index;
    int nextOrder = 0;
    for (const MenuNodeSnapshot& root : menus) {
        indexMenusRecursive(root, 0, nextOrder, index);
    }
    return index;
}

bool menuCoversCommand(
    const IndexedMenuNode& menu,
    const QString& commandName,
    const std::unordered_map<QString, CommandInfoSnapshot>& commandInfos
)
{
    if (menu.allCommands.contains(commandName)) {
        return true;
    }

    const auto it = commandInfos.find(commandName);
    if (it == commandInfos.end() || it->second.childCommands.empty()) {
        return false;
    }

    return std::all_of(
        it->second.childCommands.begin(),
        it->second.childCommands.end(),
        [&](const QString& child) { return menu.allCommands.contains(child); }
    );
}

QString derivePanelLabel(
    const PanelModel& panel,
    const std::vector<IndexedMenuNode>& menuIndex,
    const std::unordered_map<QString, CommandInfoSnapshot>& commandInfos
)
{
    if (panel.commands.empty()) {
        return {};
    }

    const IndexedMenuNode* bestMenu = nullptr;
    for (const IndexedMenuNode& candidate : menuIndex) {
        const bool coversAll
            = std::all_of(panel.commands.begin(), panel.commands.end(), [&](const QString& cmd) {
                  return menuCoversCommand(candidate, cmd, commandInfos);
              });
        if (!coversAll) {
            continue;
        }

        if (!bestMenu) {
            bestMenu = &candidate;
            continue;
        }

        if (candidate.depth > bestMenu->depth) {
            bestMenu = &candidate;
        }
        else if (candidate.depth == bestMenu->depth) {
            if (candidate.allCommands.size() < bestMenu->allCommands.size()) {
                bestMenu = &candidate;
            }
            else if (
                candidate.allCommands.size() == bestMenu->allCommands.size()
                && candidate.order < bestMenu->order
            ) {
                bestMenu = &candidate;
            }
        }
    }

    if (bestMenu) {
        return bestMenu->cleanTitle;
    }

    for (const QString& cmd : panel.commands) {
        const auto it = commandInfos.find(cmd);
        if (it != commandInfos.end() && it->second.isGroupCommand) {
            const QString cleaned = ShellModelBuilder::cleanMenuTitle(it->second.menuText);
            if (!cleaned.isEmpty()) {
                return cleaned;
            }
        }
    }

    return {};
}

bool containsForeignWidget(const ToolbarSnapshot& snap)
{
    return std::any_of(snap.entries.begin(), snap.entries.end(), [](const ToolbarEntrySnapshot& entry) {
        return entry.kind == ToolbarEntrySnapshot::Kind::ForeignWidget;
    });
}

std::vector<QString> extractCommands(const ToolbarSnapshot& snap)
{
    std::vector<QString> commands;
    for (const ToolbarEntrySnapshot& entry : snap.entries) {
        if (entry.kind == ToolbarEntrySnapshot::Kind::Command && !entry.commandName.isEmpty()) {
            commands.push_back(entry.commandName);
        }
    }
    return commands;
}

std::vector<PanelModel> splitIntoPanels(const ToolbarSnapshot& snap, bool* extractedWhatsThis = nullptr)
{
    std::vector<PanelModel> panels;
    PanelModel current;
    current.sourceToolbar = snap.name;

    auto flushCurrent = [&]() {
        if (!current.items.empty()) {
            panels.push_back(std::move(current));
            current = PanelModel {};
            current.sourceToolbar = snap.name;
        }
    };

    for (const ToolbarEntrySnapshot& entry : snap.entries) {
        switch (entry.kind) {
            case ToolbarEntrySnapshot::Kind::Separator:
                flushCurrent();
                break;
            case ToolbarEntrySnapshot::Kind::Command: {
                if (entry.commandName.isEmpty()) {
                    break;
                }
                if (extractedWhatsThis && entry.commandName == QStringLiteral("Std_WhatsThis")) {
                    *extractedWhatsThis = true;
                    break;
                }
                current.commands.push_back(entry.commandName);
                PanelItem item;
                item.kind = PanelItem::Kind::Command;
                item.commandName = entry.commandName;
                item.sourceToolbar = snap.name;
                item.actionIndex = entry.actionIndex;
                item.actionText = entry.actionText;
                current.items.push_back(std::move(item));
                break;
            }
            case ToolbarEntrySnapshot::Kind::ForeignAction: {
                PanelItem item;
                item.kind = PanelItem::Kind::ForeignAction;
                item.sourceToolbar = snap.name;
                item.actionIndex = entry.actionIndex;
                item.actionText = entry.actionText;
                current.items.push_back(std::move(item));
                break;
            }
            case ToolbarEntrySnapshot::Kind::ForeignWidget:
                break;
        }
    }

    flushCurrent();
    return panels;
}

std::size_t countPanelItems(const std::vector<PanelModel>& panels)
{
    std::size_t count = 0;
    for (const PanelModel& panel : panels) {
        count += panel.items.size();
    }
    return count;
}

}  // namespace

QString ShellModelBuilder::cleanMenuTitle(const QString& title)
{
    QString result;
    result.reserve(title.size());
    for (qsizetype i = 0; i < title.size(); ++i) {
        const QChar ch = title.at(i);
        if (ch == u'&') {
            if (i + 1 < title.size()) {
                result.append(title.at(i + 1));
                ++i;
            }
        }
        else {
            result.append(ch);
        }
    }
    return result.trimmed();
}

QString ShellModelBuilder::stripWorkbenchPrefix(const QString& toolbarTitle, const QString& workbenchTitle)
{
    const QString trimmedTitle = toolbarTitle.trimmed();
    const QString cleanWb = cleanMenuTitle(workbenchTitle);
    if (trimmedTitle.isEmpty() || cleanWb.isEmpty() || trimmedTitle.size() <= cleanWb.size()) {
        return trimmedTitle;
    }

    if (!trimmedTitle.startsWith(cleanWb, Qt::CaseInsensitive)) {
        return trimmedTitle;
    }

    qsizetype pos = cleanWb.size();
    if (!isPrefixSeparator(trimmedTitle.at(pos))) {
        return trimmedTitle;
    }

    while (pos < trimmedTitle.size() && isPrefixSeparator(trimmedTitle.at(pos))) {
        ++pos;
    }

    const QString remainder = trimmedTitle.mid(pos).trimmed();
    return remainder.isEmpty() ? trimmedTitle : remainder;
}

ShellModel ShellModelBuilder::build(const ShellModelBuildInput& input)
{
    ShellModel model;
    model.workbenchName = input.workbenchName;
    model.workbenchTitle = cleanMenuTitle(input.workbenchTitle);

    const std::vector<IndexedMenuNode> menuIndex = buildMenuIndex(input.menus);

    std::vector<TabModel> contextualTabs;
    std::vector<TabModel> workbenchTabs;

    TabModel viewSharedTab;
    viewSharedTab.id = QStringLiteral("shared:View");
    viewSharedTab.title = cleanMenuTitle(input.viewSharedTabTitle);
    if (viewSharedTab.title.isEmpty()) {
        viewSharedTab.title = QStringLiteral("View");
    }
    viewSharedTab.isShared = true;

    TabModel toolsSharedTab;
    toolsSharedTab.id = QStringLiteral("shared:Tools");
    toolsSharedTab.title = cleanMenuTitle(input.toolsSharedTabTitle);
    if (toolsSharedTab.title.isEmpty()) {
        toolsSharedTab.title = QStringLiteral("Tools");
    }
    toolsSharedTab.isShared = true;

    std::unordered_set<QString> seenQuickAccess;

    for (const ToolbarSnapshot& snap : input.toolbars) {
        if (!snap.available) {
            continue;
        }

        const QString rawTitle = snap.title.trimmed().isEmpty() ? snap.name : snap.title.trimmed();
        const bool isStandard = input.standardToolbarNames.contains(snap.name);
        const bool isContextual
            = (!isStandard && snap.policy == ToolBarItem::DefaultVisibility::Unavailable);

        // Rule T0: Std_Workbench toolbar is replaced by the Workbench Picker.
        if (isStandard && snap.name == QStringLiteral("Workbench")) {
            model.hasWorkbenchSelector = true;
            continue;
        }

        // Rule T5: User-hidden or default-hidden toolbars remain reachable via "More".
        if (!snap.visible) {
            HiddenToolbarModel hidden;
            hidden.name = snap.name;
            hidden.title = rawTitle;
            hidden.isStandard = isStandard;
            hidden.isContextual = isContextual;
            hidden.commands = extractCommands(snap);
            model.hiddenToolbars.push_back(std::move(hidden));
            continue;
        }

        // Compatibility fallback (G6): widget-bearing toolbars fall back to classic display.
        if (containsForeignWidget(snap)) {
            model.fallbackToolbars.push_back(snap.name);
            continue;
        }

        // Rule T0: Standard toolbars partition into quick access, persistent What's This, and
        // trailing shared tabs.
        if (isStandard) {
            if (snap.name == QStringLiteral("File") || snap.name == QStringLiteral("Edit")) {
                for (const ToolbarEntrySnapshot& entry : snap.entries) {
                    if (entry.kind == ToolbarEntrySnapshot::Kind::Command
                        && !entry.commandName.isEmpty()) {
                        if (entry.commandName == QStringLiteral("Std_WhatsThis")) {
                            model.hasWhatsThis = true;
                            continue;
                        }
                        if (seenQuickAccess.insert(entry.commandName).second) {
                            model.quickAccessCommands.push_back(entry.commandName);
                        }
                    }
                }
                continue;
            }

            bool foundWhatsThis = false;
            std::vector<PanelModel> panels = splitIntoPanels(snap, &foundWhatsThis);
            if (foundWhatsThis) {
                model.hasWhatsThis = true;
                if (snap.name == QStringLiteral("Help") || model.whatsThisLabel.isEmpty()) {
                    model.whatsThisLabel = rawTitle;
                }
            }
            if (panels.empty()) {
                continue;
            }

            TabModel& sharedTab = (snap.name == QStringLiteral("View")
                                   || snap.name == QStringLiteral("Individual Views"))
                ? viewSharedTab
                : toolsSharedTab;

            if (panels.size() == 1 && rawTitle.compare(sharedTab.title, Qt::CaseInsensitive) != 0) {
                panels.front().label = rawTitle;
            }
            else {
                for (PanelModel& panel : panels) {
                    panel.label = derivePanelLabel(panel, menuIndex, input.commandInfos);
                }
            }

            sharedTab.sourceToolbars.push_back(snap.name);
            for (PanelModel& panel : panels) {
                sharedTab.panels.push_back(std::move(panel));
            }
            continue;
        }

        bool foundWhatsThis = false;
        std::vector<PanelModel> panels = splitIntoPanels(snap, &foundWhatsThis);
        if (foundWhatsThis) {
            model.hasWhatsThis = true;
            if (model.whatsThisLabel.isEmpty()) {
                model.whatsThisLabel = stripWorkbenchPrefix(rawTitle, model.workbenchTitle);
            }
        }
        const std::size_t totalItems = countPanelItems(panels);
        if (totalItems == 0) {
            continue;
        }

        // Rule T1: Strip leading workbench name prefix when non-empty remainder stays.
        const QString tabTitle = stripWorkbenchPrefix(rawTitle, model.workbenchTitle);
        std::vector<TabModel>& targetTabs = isContextual ? contextualTabs : workbenchTabs;

        // Rule T3: Toolbars with <= tinyTabMaxCommands commands merge into previous tab.
        if (input.tinyTabMaxCommands > 0 && static_cast<int>(totalItems) <= input.tinyTabMaxCommands
            && !targetTabs.empty()) {
            PanelModel merged;
            merged.label = tabTitle;
            merged.sourceToolbar = snap.name;
            for (PanelModel& panel : panels) {
                for (QString& cmd : panel.commands) {
                    merged.commands.push_back(std::move(cmd));
                }
                for (PanelItem& item : panel.items) {
                    merged.items.push_back(std::move(item));
                }
            }
            targetTabs.back().panels.push_back(std::move(merged));
            targetTabs.back().sourceToolbars.push_back(snap.name);
            continue;
        }

        // Rule T2: Derive panel labels from deepest covering menu or first group command.
        for (PanelModel& panel : panels) {
            panel.label = derivePanelLabel(panel, menuIndex, input.commandInfos);
        }

        TabModel tab;
        tab.id = (isContextual ? QStringLiteral("ctx:") : QStringLiteral("wb:")) + snap.name;
        tab.title = tabTitle;
        tab.panels = std::move(panels);
        tab.sourceToolbars.push_back(snap.name);
        tab.isContextual = isContextual;
        tab.isShared = false;
        targetTabs.push_back(std::move(tab));
    }

    // Rule T4 + T1 + T0 ordering: contextual tabs first, regular workbench tabs, shared tabs last.
    model.tabs.reserve(contextualTabs.size() + workbenchTabs.size() + 2);
    for (TabModel& tab : contextualTabs) {
        model.tabs.push_back(std::move(tab));
    }
    for (TabModel& tab : workbenchTabs) {
        model.tabs.push_back(std::move(tab));
    }
    if (!viewSharedTab.panels.empty()) {
        model.tabs.push_back(std::move(viewSharedTab));
    }
    if (!toolsSharedTab.panels.empty()) {
        model.tabs.push_back(std::move(toolsSharedTab));
    }

    return model;
}

}  // namespace Gui
