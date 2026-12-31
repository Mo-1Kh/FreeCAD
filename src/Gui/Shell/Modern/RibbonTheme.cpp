// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <algorithm>
#include <cmath>

#include <QApplication>
#include <QPalette>
#include <QWidget>

#include <Base/Color.h>

#include "Application.h"
#include "Shell/Modern/RibbonTheme.h"
#include "StyleParameters/ParameterManager.h"
#include "StyleParameters/Value.h"

namespace Gui
{

namespace
{

double linearizeChannel(double c)
{
    return c <= 0.03928 ? (c / 12.92) : std::pow((c + 0.055) / 1.055, 2.4);
}

std::optional<QColor> resolveStyleColor(const StyleParameters::ParameterManager* manager, const char* name)
{
    if (!manager) {
        return std::nullopt;
    }
    const auto color = StyleParameters::valueAs<Base::Color>(manager->resolve(name));
    if (!color.has_value()) {
        return std::nullopt;
    }
    QColor qc = color->asValue<QColor>();
    if (!qc.isValid()) {
        return std::nullopt;
    }
    return qc;
}

}  // namespace

QColor RibbonThemeColors::blend(const QColor& from, const QColor& to, double ratio)
{
    const double t = std::clamp(ratio, 0.0, 1.0);
    const double inv = 1.0 - t;
    return QColor::fromRgbF(
        static_cast<float>(from.redF() * inv + to.redF() * t),
        static_cast<float>(from.greenF() * inv + to.greenF() * t),
        static_cast<float>(from.blueF() * inv + to.blueF() * t),
        static_cast<float>(from.alphaF() * inv + to.alphaF() * t)
    );
}

double RibbonThemeColors::relativeLuminance(const QColor& color)
{
    const double r = linearizeChannel(color.redF());
    const double g = linearizeChannel(color.greenF());
    const double b = linearizeChannel(color.blueF());
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
}

double RibbonThemeColors::contrastRatio(const QColor& a, const QColor& b)
{
    const double lumA = relativeLuminance(a);
    const double lumB = relativeLuminance(b);
    const double lighter = std::max(lumA, lumB);
    const double darker = std::min(lumA, lumB);
    return (lighter + 0.05) / (darker + 0.05);
}

QColor RibbonThemeColors::contrastingText(const QColor& background)
{
    const QColor white(255, 255, 255);
    const QColor black(0, 0, 0);
    return contrastRatio(background, white) >= contrastRatio(background, black) ? white : black;
}

RibbonThemeColors RibbonThemeColors::resolve(const QWidget* widget)
{
    const QPalette pal = widget ? widget->palette() : QApplication::palette();
    const bool hasStyleSheet = qApp && !qApp->styleSheet().isEmpty();
    const StyleParameters::ParameterManager* pm = (hasStyleSheet && Application::Instance)
        ? Application::Instance->styleParameterManager()
        : nullptr;

    RibbonThemeColors theme;

    const QColor baseWindow
        = resolveStyleColor(pm, "GeneralBackgroundColor").value_or(pal.color(QPalette::Window));
    theme.textPrimary
        = resolveStyleColor(pm, "TextForegroundColor").value_or(pal.color(QPalette::WindowText));
    theme.isDark = relativeLuminance(baseWindow) < 0.35;

    theme.ribbonBackground = baseWindow;
    theme.panelBackground = resolveStyleColor(pm, "InActiveTabBackgroundColor")
                                .value_or(
                                    theme.isDark ? blend(baseWindow, QColor(255, 255, 255), 0.04)
                                                 : blend(baseWindow, QColor(0, 0, 0), 0.03)
                                );

    theme.cardBackground = resolveStyleColor(pm, "ButtonBottomBackgroundColor")
                               .value_or(
                                   theme.isDark ? blend(baseWindow, QColor(255, 255, 255), 0.07)
                                                : blend(baseWindow, QColor(255, 255, 255), 0.55)
                               );

    theme.cardHoverBackground = resolveStyleColor(pm, "GeneralBackgroundHoverColor")
                                    .value_or(blend(theme.cardBackground, theme.textPrimary, 0.10));

    theme.popupBackground = resolveStyleColor(pm, "MenuBackgroundColor")
                                .value_or(
                                    theme.isDark ? blend(baseWindow, QColor(0, 0, 0), 0.18)
                                                 : pal.color(QPalette::Base)
                                );

    theme.borderColor = resolveStyleColor(pm, "GeneralBorderColor")
                            .value_or(blend(baseWindow, theme.textPrimary, 0.22));
    if (contrastRatio(theme.borderColor, baseWindow) < 1.12) {
        theme.borderColor = blend(baseWindow, theme.textPrimary, 0.22);
    }

    theme.separatorColor = blend(theme.panelBackground, theme.textPrimary, theme.isDark ? 0.18 : 0.16);
    theme.textMuted = blend(theme.ribbonBackground, theme.textPrimary, 0.65);

    QColor accent = resolveStyleColor(pm, "AccentColor").value_or(pal.color(QPalette::Highlight));
    if (!accent.isValid() || accent.alpha() == 0
        || contrastRatio(accent, theme.ribbonBackground) < 1.25) {
        accent = theme.isDark ? QColor(45, 108, 204) : QColor(38, 102, 198);
    }
    accent.setAlpha(255);
    theme.neutralAccent = accent;

    const QColor palHighlightText = pal.color(QPalette::HighlightedText);
    if (contrastRatio(theme.neutralAccent, palHighlightText) >= 4.5) {
        theme.neutralAccentText = palHighlightText;
    }
    else {
        theme.neutralAccentText = contrastingText(theme.neutralAccent);
    }

    return theme;
}

}  // namespace Gui
