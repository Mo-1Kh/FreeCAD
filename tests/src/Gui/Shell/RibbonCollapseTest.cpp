// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <gtest/gtest.h>

#include "Gui/Shell/Modern/RibbonPanel.h"
#include "Gui/Shell/Modern/RibbonTheme.h"

namespace
{

using Gui::RibbonPanelDisplayMode;
using Gui::RibbonPanelWidthHints;
using Gui::RibbonThemeColors;
using Gui::solveRibbonCollapseModes;

TEST(RibbonCollapseTest, AllPanelsRemainLargeWhenWidthIsSufficient)
{
    const std::vector<RibbonPanelWidthHints> hints {
        {.large = 180, .small = 120, .iconOnly = 64, .collapsed = 56},
        {.large = 240, .small = 150, .iconOnly = 80, .collapsed = 60},
        {.large = 160, .small = 110, .iconOnly = 60, .collapsed = 52},
    };

    const auto modes = solveRibbonCollapseModes(hints, 584, 2);
    ASSERT_EQ(modes.size(), 3U);
    EXPECT_EQ(modes[0], RibbonPanelDisplayMode::Large);
    EXPECT_EQ(modes[1], RibbonPanelDisplayMode::Large);
    EXPECT_EQ(modes[2], RibbonPanelDisplayMode::Large);
}

TEST(RibbonCollapseTest, CollapsesRightToLeftThroughSmallIconOnlyAndCollapsedStages)
{
    const std::vector<RibbonPanelWidthHints> hints {
        {.large = 200, .small = 140, .iconOnly = 80, .collapsed = 55},
        {.large = 200, .small = 140, .iconOnly = 80, .collapsed = 55},
        {.large = 200, .small = 140, .iconOnly = 80, .collapsed = 55},
    };
    // Full Large = 600.

    // 550 -> rightmost drops to Small (200 + 200 + 140 = 540 <= 550).
    {
        const auto modes = solveRibbonCollapseModes(hints, 550, 0);
        EXPECT_EQ(modes[0], RibbonPanelDisplayMode::Large);
        EXPECT_EQ(modes[1], RibbonPanelDisplayMode::Large);
        EXPECT_EQ(modes[2], RibbonPanelDisplayMode::Small);
    }

    // 490 -> rightmost two drop to Small (200 + 140 + 140 = 480 <= 490).
    {
        const auto modes = solveRibbonCollapseModes(hints, 490, 0);
        EXPECT_EQ(modes[0], RibbonPanelDisplayMode::Large);
        EXPECT_EQ(modes[1], RibbonPanelDisplayMode::Small);
        EXPECT_EQ(modes[2], RibbonPanelDisplayMode::Small);
    }

    // 370 -> all Small = 420 > 370, so rightmost drops to IconOnly (140 + 140 + 80 = 360 <= 370).
    {
        const auto modes = solveRibbonCollapseModes(hints, 370, 0);
        EXPECT_EQ(modes[0], RibbonPanelDisplayMode::Small);
        EXPECT_EQ(modes[1], RibbonPanelDisplayMode::Small);
        EXPECT_EQ(modes[2], RibbonPanelDisplayMode::IconOnly);
    }

    // 220 -> all IconOnly = 240 > 220, so rightmost drops to Collapsed (80 + 80 + 55 = 215 <= 220).
    {
        const auto modes = solveRibbonCollapseModes(hints, 220, 0);
        EXPECT_EQ(modes[0], RibbonPanelDisplayMode::IconOnly);
        EXPECT_EQ(modes[1], RibbonPanelDisplayMode::IconOnly);
        EXPECT_EQ(modes[2], RibbonPanelDisplayMode::Collapsed);
    }

    // 120 -> all panels collapse to panel dropdown buttons.
    {
        const auto modes = solveRibbonCollapseModes(hints, 120, 0);
        EXPECT_EQ(modes[0], RibbonPanelDisplayMode::Collapsed);
        EXPECT_EQ(modes[1], RibbonPanelDisplayMode::Collapsed);
        EXPECT_EQ(modes[2], RibbonPanelDisplayMode::Collapsed);
    }
}

TEST(RibbonCollapseTest, SkipsStageWhenSingleButtonSmallModeIsNotNarrowerThanLarge)
{
    const std::vector<RibbonPanelWidthHints> hints {
        {.large = 150, .small = 100, .iconOnly = 60, .collapsed = 54},
        // Single-button panel where Small (icon beside long text) is wider than Large (text under icon)
        {.large = 90, .small = 115, .iconOnly = 48, .collapsed = 54},
    };

    // Full Large = 240. At 200 px:
    // Stage 1 skips panel 1 (115 >= 90) and shrinks panel 0 to Small (100 + 90 = 190 <= 200).
    const auto modesAt200 = solveRibbonCollapseModes(hints, 200, 0);
    EXPECT_EQ(modesAt200[0], RibbonPanelDisplayMode::Small);
    EXPECT_EQ(modesAt200[1], RibbonPanelDisplayMode::Large);

    // At 155 px: Stage 2 shrinks panel 1 directly from Large (90) to IconOnly (48): 100 + 48 = 148
    // <= 155.
    const auto modesAt155 = solveRibbonCollapseModes(hints, 155, 0);
    EXPECT_EQ(modesAt155[0], RibbonPanelDisplayMode::Small);
    EXPECT_EQ(modesAt155[1], RibbonPanelDisplayMode::IconOnly);
}

TEST(RibbonCollapseTest, ContrastingTextMeetsWcagContrastRatio)
{
    const QColor samples[] = {
        QColor(38, 102, 198),
        QColor(59, 122, 217),
        QColor(217, 118, 36),
        QColor(240, 240, 240),
        QColor(42, 45, 52),
    };

    for (const QColor& bg : samples) {
        const QColor fg = RibbonThemeColors::contrastingText(bg);
        EXPECT_GE(RibbonThemeColors::contrastRatio(bg, fg), 4.5);
    }
}

}  // namespace
