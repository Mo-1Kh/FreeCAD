// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <algorithm>

#include <QAccessible>
#include <QApplication>
#include <QCoreApplication>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QResizeEvent>
#include <QToolTip>
#include <QWhatsThis>
#include <QWheelEvent>

#include "Shell/Modern/RibbonTabBar.h"
#include "Shell/Modern/RibbonTheme.h"

namespace Gui
{

namespace
{
constexpr int HorizontalOuterPadding = 2;
constexpr int TabHorizontalPadding = 12;
constexpr int TabVerticalPadding = 5;
constexpr int TabGap = 4;
constexpr int SharedGroupExtraGap = 12;
constexpr int TabCornerRadius = 5;
constexpr int ScrollButtonWidth = 22;
constexpr int ScrollStepPixels = 96;
}  // namespace

RibbonTabBar::RibbonTabBar(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("ModernRibbonTabBar"));
    setMouseTracking(true);
    setFocusPolicy(Qt::TabFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(QCoreApplication::translate("Gui::Shell", "Tool Tabs"));
}

RibbonTabBar::~RibbonTabBar()
{
    setWhatsThisNavigationActive(false);
}

void RibbonTabBar::setWhatsThisNavigationActive(bool active)
{
    if (!qApp) {
        _whatsThisFilterInstalled = false;
        _swallowNextWhatsThisRelease = false;
        return;
    }

    if (active) {
        // Re-install so this filter sits ahead of Qt's QWhatsThat global event filter.
        if (_whatsThisFilterInstalled) {
            qApp->removeEventFilter(this);
        }
        qApp->installEventFilter(this);
        _whatsThisFilterInstalled = true;
        _swallowNextWhatsThisRelease = false;
    }
    else if (_whatsThisFilterInstalled) {
        qApp->removeEventFilter(this);
        _whatsThisFilterInstalled = false;
        _swallowNextWhatsThisRelease = false;
    }
}

bool RibbonTabBar::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == this && QWhatsThis::inWhatsThisMode()) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton && handleLeftPress(me->position().toPoint())) {
                _swallowNextWhatsThisRelease = true;
                return true;
            }
        }
        else if (event->type() == QEvent::MouseButtonRelease) {
            auto* me = static_cast<QMouseEvent*>(event);
            if (me->button() == Qt::LeftButton && _swallowNextWhatsThisRelease) {
                _swallowNextWhatsThisRelease = false;
                return true;
            }
        }
        else if (event->type() == QEvent::WhatsThis) {
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void RibbonTabBar::setTabs(const std::vector<RibbonTabItem>& tabs, int preferredIndex)
{
    const QString previousId = currentTabId();
    const bool sameTabs = (_tabs == tabs);
    _tabs = tabs;
    if (!sameTabs) {
        invalidateLayoutCache();
    }

    int targetIndex = preferredIndex;
    if (targetIndex < 0 || targetIndex >= tabCount()) {
        if (!previousId.isEmpty()) {
            targetIndex = indexOfTabId(previousId);
        }
        if ((targetIndex < 0 || targetIndex >= tabCount()) && !_tabs.empty()) {
            targetIndex = 0;
        }
    }
    if (_tabs.empty()) {
        targetIndex = -1;
    }

    if (_hoveredIndex >= tabCount()) {
        _hoveredIndex = -1;
    }

    const bool indexChanged = (_currentIndex != targetIndex);
    _currentIndex = targetIndex;
    clampScrollOffset();
    if (_currentIndex >= 0) {
        ensureTabVisible(_currentIndex);
    }
    updateAccessibilityState();
    updateGeometry();
    update();

    if (indexChanged) {
        Q_EMIT currentIndexChanged(_currentIndex);
    }
}

void RibbonTabBar::setCurrentIndex(int index)
{
    if (_tabs.empty()) {
        index = -1;
    }
    else {
        index = std::clamp(index, 0, tabCount() - 1);
    }

    if (_currentIndex == index) {
        return;
    }

    _currentIndex = index;
    if (_currentIndex >= 0) {
        ensureTabVisible(_currentIndex);
    }
    updateAccessibilityState();
    update();
    Q_EMIT currentIndexChanged(_currentIndex);
}

QString RibbonTabBar::currentTabId() const
{
    return tabIdAt(_currentIndex);
}

QString RibbonTabBar::tabIdAt(int index) const
{
    if (index < 0 || index >= tabCount()) {
        return {};
    }
    return _tabs[static_cast<std::size_t>(index)].id;
}

QString RibbonTabBar::tabTitleAt(int index) const
{
    if (index < 0 || index >= tabCount()) {
        return {};
    }
    return _tabs[static_cast<std::size_t>(index)].title;
}

int RibbonTabBar::indexOfTabId(const QString& id) const
{
    if (id.isEmpty()) {
        return -1;
    }
    for (std::size_t i = 0; i < _tabs.size(); ++i) {
        if (_tabs[i].id == id) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

QRect RibbonTabBar::tabRect(int index) const
{
    rebuildLayoutCache();
    if (index < 0 || index >= static_cast<int>(_unscrolledRects.size())) {
        return {};
    }
    return _unscrolledRects[static_cast<std::size_t>(index)].translated(-_scrollOffset, 0);
}

QSize RibbonTabBar::sizeHint() const
{
    rebuildLayoutCache();
    return {std::max(120, _totalWidth), _cachedHeight};
}

QSize RibbonTabBar::minimumSizeHint() const
{
    rebuildLayoutCache();
    return {std::min(96, std::max(48, _totalWidth)), _cachedHeight};
}

void RibbonTabBar::invalidateLayoutCache()
{
    _layoutValid = false;
}

void RibbonTabBar::rebuildLayoutCache() const
{
    if (_layoutValid) {
        return;
    }

    QFont boldFont = font();
    boldFont.setBold(true);
    const QFontMetrics fm(boldFont);

    const int pillHeight = fm.height() + TabVerticalPadding * 2;
    _cachedHeight = pillHeight + 4;
    _unscrolledRects.clear();
    _unscrolledRects.reserve(_tabs.size());
    _sharedDividerX = -1;

    int x = HorizontalOuterPadding;
    bool seenNonShared = false;
    bool placedSharedDivider = false;

    for (const RibbonTabItem& tab : _tabs) {
        if (tab.isShared && seenNonShared && !placedSharedDivider) {
            _sharedDividerX = x + SharedGroupExtraGap / 2;
            x += SharedGroupExtraGap;
            placedSharedDivider = true;
        }
        if (!tab.isShared) {
            seenNonShared = true;
        }

        const int textWidth = fm.horizontalAdvance(tab.title);
        const int tabWidth = std::max(44, textWidth + TabHorizontalPadding * 2);
        _unscrolledRects.emplace_back(x, 2, tabWidth, pillHeight);
        x += tabWidth + TabGap;
    }

    _totalWidth = _tabs.empty() ? (HorizontalOuterPadding * 2)
                                : (x - TabGap + HorizontalOuterPadding);
    _layoutValid = true;
}

int RibbonTabBar::totalContentWidth() const
{
    rebuildLayoutCache();
    return _totalWidth;
}

bool RibbonTabBar::hasOverflow() const
{
    return totalContentWidth() > width() && width() > (ScrollButtonWidth * 2 + 16);
}

int RibbonTabBar::viewportRightEdge() const
{
    if (!hasOverflow()) {
        return width();
    }
    return std::max(0, width() - ScrollButtonWidth * 2 - 4);
}

QRect RibbonTabBar::leftScrollButtonRect() const
{
    if (!hasOverflow()) {
        return {};
    }
    return {width() - ScrollButtonWidth * 2 - 2, 2, ScrollButtonWidth, height() - 4};
}

QRect RibbonTabBar::rightScrollButtonRect() const
{
    if (!hasOverflow()) {
        return {};
    }
    return {width() - ScrollButtonWidth, 2, ScrollButtonWidth, height() - 4};
}

void RibbonTabBar::clampScrollOffset()
{
    if (!hasOverflow()) {
        _scrollOffset = 0;
        return;
    }
    const int maxOffset = std::max(0, totalContentWidth() - viewportRightEdge());
    _scrollOffset = std::clamp(_scrollOffset, 0, maxOffset);
}

void RibbonTabBar::ensureTabVisible(int index)
{
    rebuildLayoutCache();
    if (index < 0 || index >= static_cast<int>(_unscrolledRects.size()) || !hasOverflow()) {
        clampScrollOffset();
        return;
    }

    const QRect rect = _unscrolledRects[static_cast<std::size_t>(index)];
    const int viewportWidth = viewportRightEdge();
    if (rect.left() - _scrollOffset < HorizontalOuterPadding) {
        _scrollOffset = std::max(0, rect.left() - HorizontalOuterPadding);
    }
    else if (rect.right() - _scrollOffset > viewportWidth - HorizontalOuterPadding) {
        _scrollOffset = rect.right() - (viewportWidth - HorizontalOuterPadding);
    }
    clampScrollOffset();
}

int RibbonTabBar::hitTestTab(const QPoint& pos) const
{
    if (pos.x() >= viewportRightEdge()) {
        return -1;
    }
    rebuildLayoutCache();
    const QPoint contentPos(pos.x() + _scrollOffset, pos.y());
    for (std::size_t i = 0; i < _unscrolledRects.size(); ++i) {
        if (_unscrolledRects[i].contains(contentPos)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

RibbonTabBar::ScrollButton RibbonTabBar::hitTestScrollButton(const QPoint& pos) const
{
    if (!hasOverflow()) {
        return ScrollButton::None;
    }
    if (leftScrollButtonRect().contains(pos)) {
        return ScrollButton::Left;
    }
    if (rightScrollButtonRect().contains(pos)) {
        return ScrollButton::Right;
    }
    return ScrollButton::None;
}

void RibbonTabBar::updateAccessibilityState()
{
    if (_currentIndex >= 0 && _currentIndex < tabCount()) {
        const QString desc = QCoreApplication::translate("Gui::Shell", "%1 (%2 of %3)")
                                 .arg(
                                     _tabs[static_cast<std::size_t>(_currentIndex)].title,
                                     QString::number(_currentIndex + 1),
                                     QString::number(tabCount())
                                 );
        setAccessibleDescription(desc);
    }
    else {
        setAccessibleDescription({});
    }

    if (QAccessible::isActive()) {
        QAccessibleEvent ev(this, QAccessible::Selection);
        QAccessible::updateAccessibility(&ev);
    }
}

void RibbonTabBar::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);
    rebuildLayoutCache();

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const RibbonThemeColors theme = RibbonThemeColors::resolve(this);

    painter.save();
    painter.setClipRect(QRect(0, 0, viewportRightEdge(), height()));

    if (_sharedDividerX >= 0) {
        const int divX = _sharedDividerX - _scrollOffset;
        painter.setPen(QPen(theme.separatorColor, 1.0));
        painter.drawLine(divX, 6, divX, height() - 6);
    }

    QFont normalFont = font();
    normalFont.setBold(false);
    QFont boldFont = font();
    boldFont.setBold(true);

    for (std::size_t i = 0; i < _tabs.size(); ++i) {
        const int idx = static_cast<int>(i);
        const RibbonTabItem& tab = _tabs[i];
        const QRect rect = _unscrolledRects[i].translated(-_scrollOffset, 0);
        if (rect.right() < 0 || rect.left() > viewportRightEdge()) {
            continue;
        }

        const bool isActive = (idx == _currentIndex);
        const bool isHovered = (idx == _hoveredIndex);
        const QColor accent = tab.accentColor.value_or(theme.neutralAccent);

        if (isActive) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(accent);
            painter.drawRoundedRect(QRectF(rect), TabCornerRadius, TabCornerRadius);

            if (hasFocus()) {
                QColor focusRing = RibbonThemeColors::contrastingText(accent);
                focusRing.setAlpha(180);
                QPen focusPen(focusRing, 1.0, Qt::DotLine);
                painter.setPen(focusPen);
                painter.setBrush(Qt::NoBrush);
                painter.drawRoundedRect(
                    QRectF(rect).adjusted(2.0, 2.0, -2.0, -2.0),
                    TabCornerRadius - 1,
                    TabCornerRadius - 1
                );
            }

            painter.setFont(boldFont);
            painter.setPen(
                tab.accentColor.has_value() ? RibbonThemeColors::contrastingText(accent)
                                            : theme.neutralAccentText
            );
            painter.drawText(rect, Qt::AlignCenter, tab.title);
        }
        else {
            if (isHovered) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme.cardHoverBackground);
                painter.drawRoundedRect(QRectF(rect), TabCornerRadius, TabCornerRadius);

                // 2 px accent underline on hover (Spec §4.5 / neutral in Phase 4)
                painter.setBrush(accent);
                const QRectF underline(
                    rect.left() + 6.0,
                    rect.bottom() - 1.5,
                    std::max(8.0, rect.width() - 12.0),
                    2.0
                );
                painter.drawRoundedRect(underline, 1.0, 1.0);
            }
            else if (tab.isContextual) {
                QColor outline = accent;
                outline.setAlpha(150);
                painter.setPen(QPen(outline, 1.0));
                painter.setBrush(RibbonThemeColors::blend(theme.ribbonBackground, accent, 0.08));
                painter.drawRoundedRect(
                    QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5),
                    TabCornerRadius,
                    TabCornerRadius
                );
            }

            painter.setFont(normalFont);
            painter.setPen(
                isHovered ? theme.textPrimary
                          : RibbonThemeColors::blend(theme.ribbonBackground, theme.textPrimary, 0.84)
            );
            painter.drawText(rect, Qt::AlignCenter, tab.title);
        }
    }

    painter.restore();

    if (hasOverflow()) {
        const int maxOffset = std::max(0, totalContentWidth() - viewportRightEdge());
        auto drawScrollBtn = [&](const QRect& rect, bool isLeft, bool enabled, bool hovered) {
            if (hovered && enabled) {
                painter.setPen(Qt::NoPen);
                painter.setBrush(theme.cardHoverBackground);
                painter.drawRoundedRect(QRectF(rect), 4.0, 4.0);
            }

            QColor arrowColor = enabled ? theme.textPrimary : theme.textMuted;
            if (!enabled) {
                arrowColor.setAlpha(110);
            }
            painter.setPen(QPen(arrowColor, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            const QPointF center = QRectF(rect).center();
            const double dx = isLeft ? -2.0 : 2.0;
            QPainterPath chevron;
            chevron.moveTo(center.x() - dx, center.y() - 4.0);
            chevron.lineTo(center.x() + dx, center.y());
            chevron.lineTo(center.x() - dx, center.y() + 4.0);
            painter.drawPath(chevron);
        };

        drawScrollBtn(
            leftScrollButtonRect(),
            true,
            _scrollOffset > 0,
            _hoveredScroll == ScrollButton::Left
        );
        drawScrollBtn(
            rightScrollButtonRect(),
            false,
            _scrollOffset < maxOffset,
            _hoveredScroll == ScrollButton::Right
        );
    }
}

void RibbonTabBar::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    const ScrollButton scrollHit = hitTestScrollButton(pos);
    const int tabHit = (scrollHit == ScrollButton::None) ? hitTestTab(pos) : -1;

    if (scrollHit != _hoveredScroll || tabHit != _hoveredIndex) {
        _hoveredScroll = scrollHit;
        _hoveredIndex = tabHit;
        update();
    }

    if (tabHit >= 0 && tabHit < tabCount()) {
        const RibbonTabItem& tab = _tabs[static_cast<std::size_t>(tabHit)];
        if (tab.isContextual) {
            QToolTip::showText(
                event->globalPosition().toPoint(),
                QCoreApplication::translate("Gui::Shell", "%1 (Contextual)").arg(tab.title),
                this,
                tabRect(tabHit)
            );
        }
    }
    QWidget::mouseMoveEvent(event);
}

bool RibbonTabBar::handleLeftPress(const QPoint& pos)
{
    const ScrollButton scrollHit = hitTestScrollButton(pos);
    if (scrollHit == ScrollButton::Left) {
        _scrollOffset -= ScrollStepPixels;
        clampScrollOffset();
        update();
        return true;
    }
    if (scrollHit == ScrollButton::Right) {
        _scrollOffset += ScrollStepPixels;
        clampScrollOffset();
        update();
        return true;
    }

    const int hit = hitTestTab(pos);
    if (hit >= 0) {
        setCurrentIndex(hit);
        return true;
    }
    return false;
}

void RibbonTabBar::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton && handleLeftPress(event->position().toPoint())) {
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void RibbonTabBar::leaveEvent(QEvent* event)
{
    if (_hoveredIndex != -1 || _hoveredScroll != ScrollButton::None) {
        _hoveredIndex = -1;
        _hoveredScroll = ScrollButton::None;
        update();
    }
    QWidget::leaveEvent(event);
}

void RibbonTabBar::wheelEvent(QWheelEvent* event)
{
    if (hasOverflow()) {
        const QPoint delta = event->angleDelta();
        const int primaryDelta = (delta.x() != 0) ? delta.x() : delta.y();
        if (primaryDelta != 0) {
            _scrollOffset -= (primaryDelta > 0 ? ScrollStepPixels / 2 : -ScrollStepPixels / 2);
            clampScrollOffset();
            update();
            event->accept();
            return;
        }
    }
    QWidget::wheelEvent(event);
}

void RibbonTabBar::keyPressEvent(QKeyEvent* event)
{
    if (tabCount() > 0) {
        switch (event->key()) {
            case Qt::Key_Left:
                setCurrentIndex(std::max(0, _currentIndex - 1));
                event->accept();
                return;
            case Qt::Key_Right:
                setCurrentIndex(std::min(tabCount() - 1, _currentIndex + 1));
                event->accept();
                return;
            case Qt::Key_Home:
                setCurrentIndex(0);
                event->accept();
                return;
            case Qt::Key_End:
                setCurrentIndex(tabCount() - 1);
                event->accept();
                return;
            default:
                break;
        }
    }
    QWidget::keyPressEvent(event);
}

void RibbonTabBar::resizeEvent(QResizeEvent* event)
{
    clampScrollOffset();
    if (_currentIndex >= 0) {
        ensureTabVisible(_currentIndex);
    }
    QWidget::resizeEvent(event);
}

void RibbonTabBar::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange) {
        setAccessibleName(QCoreApplication::translate("Gui::Shell", "Tool Tabs"));
        updateAccessibilityState();
    }
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
        || event->type() == QEvent::PaletteChange || event->type() == QEvent::LanguageChange) {
        invalidateLayoutCache();
        updateGeometry();
        update();
    }
    QWidget::changeEvent(event);
}

}  // namespace Gui
