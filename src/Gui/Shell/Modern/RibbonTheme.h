// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <optional>

#include <QColor>
#include <FCGlobal.h>

class QWidget;

namespace Gui
{

struct GuiExport RibbonThemeColors
{
    QColor ribbonBackground;
    QColor panelBackground;
    QColor cardBackground;
    QColor cardHoverBackground;
    QColor popupBackground;
    QColor borderColor;
    QColor separatorColor;
    QColor textPrimary;
    QColor textMuted;
    QColor neutralAccent;
    QColor neutralAccentText;
    bool isDark = false;

    static RibbonThemeColors resolve(const QWidget* widget);
    static QColor blend(const QColor& from, const QColor& to, double ratio);
    static double relativeLuminance(const QColor& color);
    static double contrastRatio(const QColor& a, const QColor& b);
    static QColor contrastingText(const QColor& background);
};

}  // namespace Gui
