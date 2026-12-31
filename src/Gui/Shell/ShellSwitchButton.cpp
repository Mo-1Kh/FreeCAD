// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <algorithm>
#include <optional>

#include <QApplication>
#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QMenuBar>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPen>

#include <Base/Color.h>

#include "Application.h"
#include "Command.h"
#include "Shell/ShellManager.h"
#include "Shell/ShellSwitchButton.h"
#include "StyleParameters/ParameterManager.h"
#include "StyleParameters/Value.h"

namespace Gui
{

namespace
{

constexpr int HorizontalPad = 9;
constexpr int IconExtent = 13;
constexpr int IconTextGap = 6;

QColor blendColor(const QColor& from, const QColor& to, double ratio)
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

std::optional<QColor> resolveThemeToken(const char* tokenName)
{
    const bool hasStyleSheet = qApp && !qApp->styleSheet().isEmpty();
    if (!hasStyleSheet || !Application::Instance) {
        return std::nullopt;
    }
    const StyleParameters::ParameterManager* pm = Application::Instance->styleParameterManager();
    if (!pm) {
        return std::nullopt;
    }
    const auto color = StyleParameters::valueAs<Base::Color>(pm->resolve(tokenName));
    if (!color.has_value()) {
        return std::nullopt;
    }
    const QColor qc = color->asValue<QColor>();
    return qc.isValid() ? std::optional<QColor>(qc) : std::nullopt;
}

void drawSwapIcon(QPainter& painter, const QRectF& iconRect, const QColor& color)
{
    painter.save();
    painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);

    const double left = iconRect.left() + 1.0;
    const double right = iconRect.right() - 1.0;
    const double topY = iconRect.top() + iconRect.height() * 0.30;
    const double botY = iconRect.top() + iconRect.height() * 0.70;
    const double head = 2.6;

    // Top arrow pointing right
    QPainterPath topArrow;
    topArrow.moveTo(left, topY);
    topArrow.lineTo(right, topY);
    topArrow.moveTo(right - head, topY - head * 0.85);
    topArrow.lineTo(right, topY);
    topArrow.lineTo(right - head, topY + head * 0.85);
    painter.drawPath(topArrow);

    // Bottom arrow pointing left
    QPainterPath botArrow;
    botArrow.moveTo(right, botY);
    botArrow.lineTo(left, botY);
    botArrow.moveTo(left + head, botY - head * 0.85);
    botArrow.lineTo(left, botY);
    botArrow.lineTo(left + head, botY + head * 0.85);
    painter.drawPath(botArrow);

    painter.restore();
}

}  // namespace

ShellSwitchButton::ShellSwitchButton(QWidget* parent)
    : QAbstractButton(parent)
{
    setObjectName(QStringLiteral("SwitchUiShellButton"));
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    refreshState();

    connect(this, &QAbstractButton::clicked, this, [this]() {
        if (Application::Instance) {
            Application::Instance->commandManager().runCommandByName("Std_SwitchShell");
        }
        refreshState();
    });
}

QString ShellSwitchButton::targetShellId() const
{
    return ShellManager::instance()->isClassicActive()
        ? QString::fromLatin1(ShellManager::ModernShellId)
        : QString::fromLatin1(ShellManager::ClassicShellId);
}

void ShellSwitchButton::refreshState()
{
    const bool inClassic = ShellManager::instance()->isClassicActive();
    const QString label = inClassic ? QCoreApplication::translate(
                                          "Gui::Shell",
                                          QT_TRANSLATE_NOOP("Gui::Shell", "Switch to Modern UI")
                                      )
                                    : QCoreApplication::translate(
                                          "Gui::Shell",
                                          QT_TRANSLATE_NOOP("Gui::Shell", "Switch to Classic UI")
                                      );

    const QString tip = inClassic
        ? QCoreApplication::translate(
              "Gui::Shell",
              QT_TRANSLATE_NOOP("Gui::Shell", "Switches to the Modern ribbon user interface")
          )
        : QCoreApplication::translate(
              "Gui::Shell",
              QT_TRANSLATE_NOOP("Gui::Shell", "Switches to the Classic toolbar user interface")
          );

    const bool textChanged = (text() != label);
    setText(label);
    setAccessibleName(label);
    setToolTip(tip);
    setStatusTip(tip);

    if (textChanged) {
        updateGeometry();
        notifyMenuBarGeometry();
    }
    update();
}

void ShellSwitchButton::notifyMenuBarGeometry()
{
    for (QWidget* w = parentWidget(); w != nullptr; w = w->parentWidget()) {
        w->updateGeometry();
        if (auto* mb = qobject_cast<QMenuBar*>(w)) {
            mb->adjustSize();
            mb->update();
            break;
        }
    }
}

QSize ShellSwitchButton::sizeHint() const
{
    QFont labelFont = font();
    labelFont.setWeight(QFont::Medium);
    const QFontMetrics fm(labelFont);

    const int w = HorizontalPad * 2 + IconExtent + IconTextGap + fm.horizontalAdvance(text()) + 2;
    const int h = std::max(20, fm.height() + 6);
    return {w, h};
}

QSize ShellSwitchButton::minimumSizeHint() const
{
    return sizeHint();
}

void ShellSwitchButton::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QPalette pal = palette();
    const QColor surfaceBg = resolveThemeToken("MenuBackgroundColor")
                                 .or_else([] { return resolveThemeToken("GeneralBackgroundColor"); })
                                 .value_or(pal.color(QPalette::Window));
    const QColor textColor
        = resolveThemeToken("TextForegroundColor").value_or(pal.color(QPalette::ButtonText));
    const QColor borderBase
        = resolveThemeToken("GeneralBorderColor").value_or(blendColor(surfaceBg, textColor, 0.25));
    QColor accent = resolveThemeToken("AccentColor").value_or(pal.color(QPalette::Highlight));
    if (!accent.isValid() || accent.alpha() == 0) {
        accent = QColor(45, 108, 204);
    }
    accent.setAlpha(255);

    const bool hovered = underMouse() || isDown();
    const double fillRatio = isDown() ? 0.30 : (hovered ? 0.22 : 0.13);
    const double borderRatio = hovered ? 0.72 : 0.42;

    const QRectF pill = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const double radius = std::min(5.0, pill.height() * 0.45);

    painter.setBrush(blendColor(surfaceBg, accent, fillRatio));
    painter.setPen(QPen(blendColor(borderBase, accent, borderRatio), 1.0));
    painter.drawRoundedRect(pill, radius, radius);

    if (hasFocus()) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(accent, 1.0, Qt::DotLine));
        painter.drawRoundedRect(
            pill.adjusted(2.0, 2.0, -2.0, -2.0),
            std::max(2.0, radius - 1.5),
            std::max(2.0, radius - 1.5)
        );
    }

    const QRectF iconRect(HorizontalPad, (height() - IconExtent) * 0.5, IconExtent, IconExtent);
    drawSwapIcon(painter, iconRect, hovered ? textColor : accent);

    QFont labelFont = font();
    labelFont.setWeight(QFont::Medium);
    painter.setFont(labelFont);
    painter.setPen(textColor);

    const int textLeft = HorizontalPad + IconExtent + IconTextGap;
    const QRect textRect(textLeft, 0, std::max(10, width() - textLeft - HorizontalPad + 2), height());
    painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, text());
}

void ShellSwitchButton::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange) {
        refreshState();
    }
    else if (
        event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
        || event->type() == QEvent::PaletteChange
    ) {
        updateGeometry();
        notifyMenuBarGeometry();
        update();
    }
    QAbstractButton::changeEvent(event);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void ShellSwitchButton::enterEvent(QEnterEvent* event)
#else
void ShellSwitchButton::enterEvent(QEvent* event)
#endif
{
    update();
    QAbstractButton::enterEvent(event);
}

void ShellSwitchButton::leaveEvent(QEvent* event)
{
    update();
    QAbstractButton::leaveEvent(event);
}

}  // namespace Gui
