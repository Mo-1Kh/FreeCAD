// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <gtest/gtest.h>

#include <Gui/Shell/Modern/ShellModelBuilder.h>

using namespace Gui;

namespace
{

ToolbarEntrySnapshot makeCmd(const char* name, int index = 0)
{
    ToolbarEntrySnapshot entry;
    entry.kind = ToolbarEntrySnapshot::Kind::Command;
    entry.commandName = QString::fromLatin1(name);
    entry.actionText = QString::fromLatin1(name);
    entry.actionIndex = index;
    return entry;
}

ToolbarEntrySnapshot makeSep(int index = 0)
{
    ToolbarEntrySnapshot entry;
    entry.kind = ToolbarEntrySnapshot::Kind::Separator;
    entry.actionIndex = index;
    return entry;
}

ToolbarSnapshot makeToolbar(
    const char* name,
    const char* title,
    std::initializer_list<ToolbarEntrySnapshot> entries,
    ToolBarItem::DefaultVisibility policy = ToolBarItem::DefaultVisibility::Visible,
    bool available = true,
    bool visible = true
)
{
    ToolbarSnapshot snap;
    snap.name = QString::fromLatin1(name);
    snap.title = QString::fromUtf8(title);
    snap.policy = policy;
    snap.available = available;
    snap.visible = visible;
    snap.entries.assign(entries.begin(), entries.end());
    int idx = 0;
    for (auto& entry : snap.entries) {
        entry.actionIndex = idx++;
    }
    return snap;
}

std::set<QString> defaultStandardNames()
{
    return {
        QStringLiteral("File"),
        QStringLiteral("Edit"),
        QStringLiteral("Clipboard"),
        QStringLiteral("Workbench"),
        QStringLiteral("Macro"),
        QStringLiteral("View"),
        QStringLiteral("Individual Views"),
        QStringLiteral("Structure"),
        QStringLiteral("Help"),
    };
}

}  // namespace

TEST(ShellModelBuilderTest, T0StandardToolbarsPartitionIntoPickerQuickAccessAndSharedTabs)
{
    ShellModelBuildInput input;
    input.workbenchName = QStringLiteral("PartWorkbench");
    input.workbenchTitle = QStringLiteral("Part");
    input.standardToolbarNames = defaultStandardNames();

    input.toolbars = {
        makeToolbar("File", "File", {makeCmd("Std_New"), makeCmd("Std_Open"), makeCmd("Std_Save")}),
        makeToolbar(
            "Edit",
            "Edit",
            {makeCmd("Std_Undo"), makeCmd("Std_Redo"), makeSep(), makeCmd("Std_Refresh")}
        ),
        makeToolbar(
            "Clipboard",
            "Clipboard",
            {makeCmd("Std_Cut"), makeCmd("Std_Copy")},
            ToolBarItem::DefaultVisibility::Hidden,
            true,
            false
        ),
        makeToolbar("Workbench", "Workbench", {makeCmd("Std_Workbench")}),
        makeToolbar(
            "View",
            "View",
            {makeCmd("Std_ViewFitAll"), makeCmd("Std_ViewFitSelection"), makeSep(), makeCmd("Std_DrawStyle")}
        ),
        makeToolbar(
            "Individual Views",
            "Individual Views",
            {makeCmd("Std_ViewIsometric"), makeCmd("Std_ViewFront")},
            ToolBarItem::DefaultVisibility::Hidden,
            true,
            true
        ),
        makeToolbar("Structure", "Structure", {makeCmd("Std_Part"), makeCmd("Std_Group")}),
        makeToolbar("Help", "Help", {makeCmd("Std_WhatsThis")}),
        makeToolbar(
            "Solids",
            "Solids",
            {makeCmd("Part_Box"), makeCmd("Part_Cylinder"), makeCmd("Part_Sphere")}
        ),
    };

    const ShellModel model = ShellModelBuilder::build(input);

    EXPECT_TRUE(model.hasWorkbenchSelector);
    EXPECT_TRUE(model.hasWhatsThis);
    EXPECT_EQ(model.whatsThisLabel, QStringLiteral("Help"));

    const std::vector<QString> expectedQuickAccess = {
        QStringLiteral("Std_New"),
        QStringLiteral("Std_Open"),
        QStringLiteral("Std_Save"),
        QStringLiteral("Std_Undo"),
        QStringLiteral("Std_Redo"),
        QStringLiteral("Std_Refresh"),
    };
    EXPECT_EQ(model.quickAccessCommands, expectedQuickAccess);

    ASSERT_EQ(model.tabs.size(), 3U);
    EXPECT_EQ(model.tabs[0].title, QStringLiteral("Solids"));
    EXPECT_FALSE(model.tabs[0].isShared);

    EXPECT_EQ(model.tabs[1].id, QStringLiteral("shared:View"));
    EXPECT_EQ(model.tabs[1].title, QStringLiteral("View"));
    EXPECT_TRUE(model.tabs[1].isShared);
    ASSERT_EQ(model.tabs[1].panels.size(), 3U);
    EXPECT_EQ(model.tabs[1].panels[2].label, QStringLiteral("Individual Views"));

    EXPECT_EQ(model.tabs[2].id, QStringLiteral("shared:Tools"));
    EXPECT_EQ(model.tabs[2].title, QStringLiteral("Tools"));
    EXPECT_TRUE(model.tabs[2].isShared);
    ASSERT_EQ(model.tabs[2].panels.size(), 1U);
    EXPECT_EQ(model.tabs[2].panels[0].label, QStringLiteral("Structure"));

    ASSERT_EQ(model.hiddenToolbars.size(), 1U);
    EXPECT_EQ(model.hiddenToolbars[0].name, QStringLiteral("Clipboard"));
    EXPECT_TRUE(model.hiddenToolbars[0].isStandard);
}

TEST(ShellModelBuilderTest, T1StripsLeadingWorkbenchNameOnlyOnDelimiterBoundary)
{
    EXPECT_EQ(
        ShellModelBuilder::stripWorkbenchPrefix(
            QStringLiteral("Sketcher Constraints"),
            QStringLiteral("Sketcher")
        ),
        QStringLiteral("Constraints")
    );
    EXPECT_EQ(
        ShellModelBuilder::stripWorkbenchPrefix(
            QStringLiteral("Part Design - Modeling Features"),
            QStringLiteral("&Part Design")
        ),
        QStringLiteral("Modeling Features")
    );
    EXPECT_EQ(
        ShellModelBuilder::stripWorkbenchPrefix(
            QStringLiteral("Draft: Modification"),
            QStringLiteral("draft")
        ),
        QStringLiteral("Modification")
    );
    EXPECT_EQ(
        ShellModelBuilder::stripWorkbenchPrefix(QStringLiteral("Sketcher"), QStringLiteral("Sketcher")),
        QStringLiteral("Sketcher")
    );
    EXPECT_EQ(
        ShellModelBuilder::stripWorkbenchPrefix(QStringLiteral("Solids"), QStringLiteral("Part")),
        QStringLiteral("Solids")
    );
    EXPECT_EQ(
        ShellModelBuilder::stripWorkbenchPrefix(QStringLiteral("Partisan Tools"), QStringLiteral("Part")),
        QStringLiteral("Partisan Tools")
    );
}

TEST(ShellModelBuilderTest, T2SplitsOnSeparatorsAndDerivesDeepestMenuOrGroupLabel)
{
    ShellModelBuildInput input;
    input.workbenchName = QStringLiteral("PartDesignWorkbench");
    input.workbenchTitle = QStringLiteral("Part Design");

    input.toolbars = {
        makeToolbar(
            "Modeling",
            "Part Design Modeling",
            {
                makeSep(),
                makeCmd("Cmd_Pad"),
                makeCmd("Cmd_Revolve"),
                makeCmd("Cmd_CompAdditive"),
                makeSep(),
                makeSep(),
                makeCmd("Cmd_PlainA"),
                makeCmd("Cmd_GroupPocket"),
                makeSep(),
                makeCmd("Cmd_Unmatched"),
                makeSep(),
            }
        ),
    };

    MenuNodeSnapshot additiveSubmenu;
    additiveSubmenu.title = QStringLiteral("&Additive Features");
    additiveSubmenu.commands = {
        QStringLiteral("Cmd_Pad"),
        QStringLiteral("Cmd_Revolve"),
        QStringLiteral("Cmd_Box"),
        QStringLiteral("Cmd_Cylinder"),
    };

    MenuNodeSnapshot topMenu;
    topMenu.title = QStringLiteral("&Part Design");
    topMenu.commands = {QStringLiteral("Cmd_Body")};
    topMenu.submenus = {additiveSubmenu};
    input.menus = {topMenu};

    input.commandInfos[QStringLiteral("Cmd_CompAdditive")] = CommandInfoSnapshot {
        .menuText = QStringLiteral("Additive Primitive"),
        .isGroupCommand = true,
        .childCommands = {QStringLiteral("Cmd_Box"), QStringLiteral("Cmd_Cylinder")},
    };
    input.commandInfos[QStringLiteral("Cmd_PlainA")] = CommandInfoSnapshot {
        .menuText = QStringLiteral("Plain A"),
        .isGroupCommand = false,
        .childCommands = {},
    };
    input.commandInfos[QStringLiteral("Cmd_GroupPocket")] = CommandInfoSnapshot {
        .menuText = QStringLiteral("Subtractive &Primitive"),
        .isGroupCommand = true,
        .childCommands = {QStringLiteral("Cmd_SubBox")},
    };

    const ShellModel model = ShellModelBuilder::build(input);

    ASSERT_EQ(model.tabs.size(), 1U);
    EXPECT_EQ(model.tabs[0].title, QStringLiteral("Modeling"));
    ASSERT_EQ(model.tabs[0].panels.size(), 3U);

    // Panel 0: covered by deepest submenu via group-command child expansion.
    EXPECT_EQ(model.tabs[0].panels[0].label, QStringLiteral("Additive Features"));
    EXPECT_EQ(model.tabs[0].panels[0].commands.size(), 3U);

    // Panel 1: not covered by any menu; uses first group command's cleaned menuText.
    EXPECT_EQ(model.tabs[0].panels[1].label, QStringLiteral("Subtractive Primitive"));
    EXPECT_EQ(model.tabs[0].panels[1].commands.size(), 2U);

    // Panel 2: no covering menu and no group command -> empty label.
    EXPECT_TRUE(model.tabs[0].panels[2].label.isEmpty());
    EXPECT_EQ(model.tabs[0].panels[2].commands.size(), 1U);
}

TEST(ShellModelBuilderTest, T3TinyTabsMergeIntoPreviousTabWithinSameContextualKind)
{
    ShellModelBuildInput input;
    input.workbenchName = QStringLiteral("TestWorkbench");
    input.workbenchTitle = QStringLiteral("Test");

    input.toolbars = {
        // First regular toolbar is tiny (<= 2), but has no previous regular tab -> stays a tab.
        makeToolbar("FirstTiny", "Test First", {makeCmd("Cmd_A"), makeCmd("Cmd_B")}),
        // Second regular toolbar is tiny -> merges into FirstTiny.
        makeToolbar("SecondTiny", "Test Second", {makeCmd("Cmd_C")}),
        // Contextual tiny toolbar has no previous contextual tab -> stays a contextual tab.
        makeToolbar(
            "CtxMain",
            "Test Edit",
            {makeCmd("Ctx_1")},
            ToolBarItem::DefaultVisibility::Unavailable,
            true,
            true
        ),
        // Second contextual tiny toolbar merges into CtxMain, not regular tabs.
        makeToolbar(
            "CtxTiny",
            "Test Extra",
            {makeCmd("Ctx_2"), makeCmd("Ctx_3")},
            ToolBarItem::DefaultVisibility::Unavailable,
            true,
            true
        ),
    };

    const ShellModel model = ShellModelBuilder::build(input);

    // T4 places contextual tabs before regular tabs.
    ASSERT_EQ(model.tabs.size(), 2U);

    EXPECT_TRUE(model.tabs[0].isContextual);
    EXPECT_EQ(model.tabs[0].title, QStringLiteral("Edit"));
    ASSERT_EQ(model.tabs[0].panels.size(), 2U);
    EXPECT_EQ(model.tabs[0].panels[1].label, QStringLiteral("Extra"));
    EXPECT_EQ(model.tabs[0].sourceToolbars.size(), 2U);

    EXPECT_FALSE(model.tabs[1].isContextual);
    EXPECT_EQ(model.tabs[1].title, QStringLiteral("First"));
    ASSERT_EQ(model.tabs[1].panels.size(), 2U);
    EXPECT_EQ(model.tabs[1].panels[1].label, QStringLiteral("Second"));
    EXPECT_EQ(model.tabs[1].sourceToolbars.size(), 2U);
}

TEST(ShellModelBuilderTest, T4ContextualToolbarsAppearFirstOnlyWhenAvailable)
{
    ShellModelBuildInput input;
    input.workbenchName = QStringLiteral("SketcherWorkbench");
    input.workbenchTitle = QStringLiteral("Sketcher");
    input.standardToolbarNames = defaultStandardNames();

    input.toolbars = {
        makeToolbar(
            "Sketcher",
            "Sketcher",
            {makeCmd("Sketcher_New"), makeCmd("Sketcher_Edit"), makeCmd("Sketcher_Validate")}
        ),
        makeToolbar(
            "Geometries",
            "Sketcher Geometries",
            {makeCmd("Sketcher_Line"), makeCmd("Sketcher_Circle"), makeCmd("Sketcher_Arc")},
            ToolBarItem::DefaultVisibility::Unavailable,
            true,
            true
        ),
        makeToolbar(
            "InactiveCtx",
            "Inactive Contextual",
            {makeCmd("Ctx_Hidden1"), makeCmd("Ctx_Hidden2"), makeCmd("Ctx_Hidden3")},
            ToolBarItem::DefaultVisibility::Unavailable,
            false,
            false
        ),
        makeToolbar("View", "View", {makeCmd("Std_ViewFitAll")}),
    };

    const ShellModel model = ShellModelBuilder::build(input);

    ASSERT_EQ(model.tabs.size(), 3U);
    EXPECT_EQ(model.tabs[0].id, QStringLiteral("ctx:Geometries"));
    EXPECT_EQ(model.tabs[0].title, QStringLiteral("Geometries"));
    EXPECT_TRUE(model.tabs[0].isContextual);

    EXPECT_EQ(model.tabs[1].id, QStringLiteral("wb:Sketcher"));
    EXPECT_FALSE(model.tabs[1].isContextual);

    EXPECT_EQ(model.tabs[2].id, QStringLiteral("shared:View"));
    EXPECT_TRUE(model.tabs[2].isShared);
}

TEST(ShellModelBuilderTest, T5HiddenToolbarsAreRecordedForMoreMenuAndOmittedFromTabs)
{
    ShellModelBuildInput input;
    input.workbenchName = QStringLiteral("DraftWorkbench");
    input.workbenchTitle = QStringLiteral("Draft");

    input.toolbars = {
        makeToolbar(
            "Draft Creation",
            "Draft Creation",
            {makeCmd("Draft_Line"), makeCmd("Draft_Wire"), makeCmd("Draft_Circle")},
            ToolBarItem::DefaultVisibility::Visible,
            true,
            true
        ),
        makeToolbar(
            "Draft Snap",
            "Draft Snap",
            {makeCmd("Draft_Snap_Lock"), makeCmd("Draft_Snap_Grid")},
            ToolBarItem::DefaultVisibility::Visible,
            true,
            false
        ),
    };

    const ShellModel model = ShellModelBuilder::build(input);

    ASSERT_EQ(model.tabs.size(), 1U);
    EXPECT_EQ(model.tabs[0].title, QStringLiteral("Creation"));

    ASSERT_EQ(model.hiddenToolbars.size(), 1U);
    EXPECT_EQ(model.hiddenToolbars[0].name, QStringLiteral("Draft Snap"));
    EXPECT_EQ(
        model.hiddenToolbars[0].commands,
        (std::vector<QString> {QStringLiteral("Draft_Snap_Lock"), QStringLiteral("Draft_Snap_Grid")})
    );
}

TEST(ShellModelBuilderTest, FallbackWidgetToolbarFallsBackWhileForeignActionStaysInPanel)
{
    ShellModelBuildInput input;
    input.workbenchName = QStringLiteral("AddonWorkbench");
    input.workbenchTitle = QStringLiteral("Addon");

    ToolbarEntrySnapshot foreignAction;
    foreignAction.kind = ToolbarEntrySnapshot::Kind::ForeignAction;
    foreignAction.actionText = QStringLiteral("Custom Plain Action");
    foreignAction.actionIndex = 1;

    ToolbarEntrySnapshot foreignWidget;
    foreignWidget.kind = ToolbarEntrySnapshot::Kind::ForeignWidget;
    foreignWidget.actionText = QStringLiteral("Custom Combo Widget");
    foreignWidget.actionIndex = 1;

    input.toolbars = {
        makeToolbar(
            "MixedActions",
            "Addon Actions",
            {makeCmd("Addon_Cmd1"), foreignAction, makeCmd("Addon_Cmd2")}
        ),
        makeToolbar("WidgetBar", "Addon Widget Bar", {makeCmd("Addon_Cmd3"), foreignWidget}),
    };

    const ShellModel model = ShellModelBuilder::build(input);

    ASSERT_EQ(model.fallbackToolbars.size(), 1U);
    EXPECT_EQ(model.fallbackToolbars[0], QStringLiteral("WidgetBar"));

    ASSERT_EQ(model.tabs.size(), 1U);
    EXPECT_EQ(model.tabs[0].title, QStringLiteral("Actions"));
    ASSERT_EQ(model.tabs[0].panels.size(), 1U);
    ASSERT_EQ(model.tabs[0].panels[0].items.size(), 3U);
    EXPECT_EQ(model.tabs[0].panels[0].items[1].kind, PanelItem::Kind::ForeignAction);
    EXPECT_EQ(model.tabs[0].panels[0].items[1].actionText, QStringLiteral("Custom Plain Action"));
    EXPECT_EQ(model.tabs[0].panels[0].items[1].sourceToolbar, QStringLiteral("MixedActions"));
}

TEST(ShellModelBuilderTest, T0WhatsThisFollowsWorkbenchPresenceVisibilityAndPreservesExtraHelpCommands)
{
    ShellModelBuildInput input;
    input.workbenchName = QStringLiteral("MinimalWorkbench");
    input.workbenchTitle = QStringLiteral("Minimal");
    input.standardToolbarNames = defaultStandardNames();

    // 1. Workbench without Std_WhatsThis -> hasWhatsThis is false.
    input.toolbars = {
        makeToolbar(
            "MinimalTools",
            "Minimal Tools",
            {makeCmd("Min_A"), makeCmd("Min_B"), makeCmd("Min_C")}
        ),
    };
    {
        const ShellModel model = ShellModelBuilder::build(input);
        EXPECT_FALSE(model.hasWhatsThis);
    }

    // 2. Help toolbar present but hidden by user -> hasWhatsThis is false, recorded in hiddenToolbars.
    input.toolbars.push_back(makeToolbar(
        "Help",
        "Help",
        {makeCmd("Std_WhatsThis")},
        ToolBarItem::DefaultVisibility::Visible,
        true,
        false
    ));
    {
        const ShellModel model = ShellModelBuilder::build(input);
        EXPECT_FALSE(model.hasWhatsThis);
        ASSERT_EQ(model.hiddenToolbars.size(), 1U);
        EXPECT_EQ(model.hiddenToolbars[0].name, QStringLiteral("Help"));
    }

    // 3. Help toolbar visible with extra command -> Std_WhatsThis promoted, extra command stays in
    // shared:Tools.
    input.toolbars.back()
        = makeToolbar("Help", "Help", {makeCmd("Std_WhatsThis"), makeCmd("Std_About")});
    {
        const ShellModel model = ShellModelBuilder::build(input);
        EXPECT_TRUE(model.hasWhatsThis);
        EXPECT_EQ(model.whatsThisLabel, QStringLiteral("Help"));
        ASSERT_EQ(model.tabs.size(), 2U);
        EXPECT_EQ(model.tabs[1].id, QStringLiteral("shared:Tools"));
        ASSERT_EQ(model.tabs[1].panels.size(), 1U);
        const std::vector<QString> expectedRemaining {QStringLiteral("Std_About")};
        EXPECT_EQ(model.tabs[1].panels[0].commands, expectedRemaining);
    }
}
