// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <algorithm>
#include <cmath>

#include <QAbstractScrollArea>
#include <QAccessible>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCoreApplication>
#include <QEasingCurve>
#include <QEvent>
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDevice>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollBar>
#include <QToolTip>
#include <QVBoxLayout>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <App/Application.h>
#include <Base/Parameter.h>
#include <Base/Tools.h>

#include "Action.h"
#include "Application.h"
#include "Command.h"
#include "MainWindow.h"
#include "Shell/Modern/RibbonTheme.h"
#include "Shell/Modern/ShellModelBuilder.h"
#include "Shell/Modern/WorkbenchPicker.h"
#include "Workbench.h"
#include "WorkbenchManager.h"

namespace Gui
{

namespace
{

constexpr const char* CachedTabsParamPath = "BaseApp/Preferences/Shells/Modern/UI/CachedTabs";
constexpr int ButtonMinWidth = 86;
constexpr int ButtonMaxWidth = 152;
constexpr int ButtonHorizontalPad = 10;
constexpr int PopupWidth = 430;
constexpr int PopupMaxHeight = 520;
constexpr int PopupIconExtent = 24;
constexpr int WheelStepPerNotchPx = 64;
constexpr int SmoothWheelDurationMs = 95;

void paintDownChevron(QPainter& painter, const QPointF& center, const QColor& color)
{
    painter.save();
    painter.setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath path;
    path.moveTo(center.x() - 3.0, center.y() - 1.5);
    path.lineTo(center.x(), center.y() + 1.8);
    path.lineTo(center.x() + 3.0, center.y() - 1.5);
    painter.drawPath(path);
    painter.restore();
}

QPixmap renderCrispIconPixmap(const QIcon& icon, int logicalExtent, double dpr)
{
    if (icon.isNull() || logicalExtent <= 0) {
        return {};
    }
    const double safeDpr = std::max(1.0, dpr);
    const int devicePx = static_cast<int>(std::lround(logicalExtent * safeDpr));
    QPixmap target(devicePx, devicePx);
    target.setDevicePixelRatio(safeDpr);
    target.fill(Qt::transparent);

    QPainter p(&target);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    icon.paint(&p, QRect(0, 0, logicalExtent, logicalExtent));
    return target;
}

/**
 * Custom-painted pixel-scrolled workbench list viewport.
 *
 * Avoids QListView's ScrollPerItem stepping and FreeCAD.qss QListView::item:hover
 * stylesheet re-evaluation, enables QWidgetBackingStore blit-scrolling via
 * viewport()->scroll(dx, dy), tracks touchpad pixelDelta 1:1, and interpolates
 * discrete notched mouse-wheel steps smoothly.
 */
class WorkbenchListArea final: public QAbstractScrollArea
{
public:
    explicit WorkbenchListArea(QWidget* parent = nullptr)
        : QAbstractScrollArea(parent)
    {
        setObjectName(QStringLiteral("ModernWorkbenchList"));
        setFrameShape(QFrame::NoFrame);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setFocusPolicy(Qt::TabFocus);

        viewport()->setMouseTracking(true);
        viewport()->setAutoFillBackground(true);

        if (QScrollBar* sb = verticalScrollBar()) {
            sb->setSingleStep(18);
            connect(sb, &QScrollBar::valueChanged, this, [this](int val) {
                if (!_animatingScroll) {
                    if (_scrollAnim && _scrollAnim->state() == QAbstractAnimation::Running) {
                        _scrollAnim->stop();
                    }
                    _targetScrollY = val;
                }
            });
        }

        _scrollAnim = new QVariantAnimation(this);
        _scrollAnim->setDuration(SmoothWheelDurationMs);
        _scrollAnim->setEasingCurve(QEasingCurve::OutCubic);
        connect(_scrollAnim, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            if (QScrollBar* sb = verticalScrollBar()) {
                Base::StateLocker lock(_animatingScroll);
                sb->setValue(v.toInt());
            }
        });
    }

    std::function<void(int)> onRowActivated;

    void setTheme(const RibbonThemeColors& theme)
    {
        _theme = theme;
        QPalette vp = viewport()->palette();
        vp.setColor(QPalette::Window, _theme.popupBackground);
        vp.setColor(QPalette::Base, _theme.popupBackground);
        viewport()->setPalette(vp);
        viewport()->update();
    }

    void refreshTranslations()
    {
        _currentBadgeText = QCoreApplication::translate("Gui::Shell", "Current");
        invalidateFontMetrics();
        rebuildRowGeometry();
        viewport()->update();
    }

    void setEntries(std::vector<WorkbenchPickerEntry> entries)
    {
        _allEntries = std::move(entries);
        _filter.clear();
        rebuildFilter();
    }

    void setFilter(const QString& text)
    {
        const QString trimmed = text.trimmed();
        if (_filter == trimmed) {
            return;
        }
        _filter = trimmed;
        rebuildFilter();
    }

    int rowCount() const
    {
        return static_cast<int>(_filteredIndices.size());
    }

    const WorkbenchPickerEntry* entryAt(int row) const
    {
        if (row < 0 || row >= rowCount()) {
            return nullptr;
        }
        const std::size_t idx = _filteredIndices[static_cast<std::size_t>(row)];
        return idx < _allEntries.size() ? &_allEntries[idx] : nullptr;
    }

    int currentWorkbenchRow() const
    {
        for (std::size_t i = 0; i < _filteredIndices.size(); ++i) {
            if (_allEntries[_filteredIndices[i]].isCurrent) {
                return static_cast<int>(i);
            }
        }
        return _filteredIndices.empty() ? -1 : 0;
    }

    int highlightedRow() const
    {
        return _highlightedRow;
    }

    void setHighlightedRow(int row, bool centerInView = false)
    {
        const int clamped = (rowCount() > 0) ? std::clamp(row, 0, rowCount() - 1) : -1;
        if (_highlightedRow == clamped && !centerInView) {
            return;
        }
        const int prev = _highlightedRow;
        _highlightedRow = clamped;
        if (prev >= 0) {
            viewport()->update(rowViewportRect(prev));
        }
        if (_highlightedRow >= 0) {
            ensureRowVisible(_highlightedRow, centerInView);
            viewport()->update(rowViewportRect(_highlightedRow));
            updateAccessibleRowDescription();
        }
    }

    int totalContentHeight() const
    {
        return _rowEnds.empty() ? 0 : _rowEnds.back();
    }

protected:
    void scrollContentsBy(int dx, int dy) override
    {
        viewport()->scroll(dx, dy);
    }

    void resizeEvent(QResizeEvent* event) override
    {
        QAbstractScrollArea::resizeEvent(event);
        updateScrollBarRange();
    }

    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::FontChange) {
            invalidateFontMetrics();
            rebuildRowGeometry();
            viewport()->update();
        }
        else if (event->type() == QEvent::LanguageChange) {
            refreshTranslations();
        }
        QAbstractScrollArea::changeEvent(event);
    }

    void wheelEvent(QWheelEvent* event) override
    {
        QScrollBar* sb = verticalScrollBar();
        if (!sb || sb->maximum() <= 0) {
            event->accept();
            return;
        }

        const QPoint pixelDelta = event->pixelDelta();
        const QPoint angleDelta = event->angleDelta();
        const bool isHighResTouchpad
            = (!pixelDelta.isNull() || event->deviceType() == QInputDevice::DeviceType::TouchPad
               || event->source() != Qt::MouseEventNotSynthesized);
        const bool isOffscreen = (QGuiApplication::platformName() == QLatin1String("offscreen"));

        if (isHighResTouchpad || isOffscreen) {
            if (_scrollAnim->state() == QAbstractAnimation::Running) {
                _scrollAnim->stop();
            }
            int dy = 0;
            if (pixelDelta.y() != 0) {
                dy = -pixelDelta.y();
            }
            else if (angleDelta.y() != 0) {
                dy = -(angleDelta.y() * WheelStepPerNotchPx) / 120;
            }
            if (dy != 0) {
                const int next = std::clamp(sb->value() + dy, sb->minimum(), sb->maximum());
                _targetScrollY = next;
                sb->setValue(next);
            }
            event->accept();
            return;
        }

        if (angleDelta.y() != 0) {
            const int baseTarget = (_scrollAnim->state() == QAbstractAnimation::Running)
                ? _targetScrollY
                : sb->value();
            const int dy = -(angleDelta.y() * WheelStepPerNotchPx) / 120;
            _targetScrollY = std::clamp(baseTarget + dy, sb->minimum(), sb->maximum());

            if (_targetScrollY != sb->value()) {
                _scrollAnim->stop();
                _scrollAnim->setStartValue(sb->value());
                _scrollAnim->setEndValue(_targetScrollY);
                _scrollAnim->start();
            }
            event->accept();
            return;
        }

        QAbstractScrollArea::wheelEvent(event);
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const int hit = rowAtViewportY(static_cast<int>(std::lround(event->position().y())));
        if (hit != _hoveredRow) {
            const int prev = _hoveredRow;
            _hoveredRow = hit;
            if (prev >= 0) {
                viewport()->update(rowViewportRect(prev));
            }
            if (_hoveredRow >= 0) {
                viewport()->update(rowViewportRect(_hoveredRow));
            }
        }
        if (const WorkbenchPickerEntry* entry = entryAt(hit); entry && !entry->description.isEmpty()) {
            QToolTip::showText(
                event->globalPosition().toPoint(),
                entry->description,
                viewport(),
                rowViewportRect(hit)
            );
        }
        QAbstractScrollArea::mouseMoveEvent(event);
    }

    void leaveEvent(QEvent* event) override
    {
        if (_hoveredRow >= 0) {
            const int prev = _hoveredRow;
            _hoveredRow = -1;
            viewport()->update(rowViewportRect(prev));
        }
        QAbstractScrollArea::leaveEvent(event);
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton) {
            const int hit = rowAtViewportY(static_cast<int>(std::lround(event->position().y())));
            if (hit >= 0) {
                setHighlightedRow(hit);
                if (onRowActivated) {
                    onRowActivated(hit);
                }
                event->accept();
                return;
            }
        }
        QAbstractScrollArea::mousePressEvent(event);
    }

    void paintEvent(QPaintEvent* event) override
    {
        QPainter painter(viewport());
        const QRect dirty = event->rect();
        painter.setClipRect(dirty);
        painter.fillRect(dirty, _theme.popupBackground);

        if (_filteredIndices.empty()) {
            return;
        }

        ensureFontMetrics();
        painter.setRenderHint(QPainter::Antialiasing, true);

        const int scrollY = verticalScrollBar() ? verticalScrollBar()->value() : 0;
        const int firstContentY = std::max(0, dirty.top() + scrollY);
        const int lastContentY = dirty.bottom() + scrollY;

        const auto firstIt = std::upper_bound(_rowEnds.begin(), _rowEnds.end(), firstContentY);
        const std::size_t startRow = static_cast<std::size_t>(std::distance(_rowEnds.begin(), firstIt));

        const int vpWidth = viewport()->width();
        const int badgeW = _fmBadge->horizontalAdvance(_currentBadgeText) + 14;
        const int badgeH = _fmBadge->height() + 4;

        for (std::size_t r = startRow; r < _filteredIndices.size(); ++r) {
            const int rowTop = (r == 0 ? 0 : _rowEnds[r - 1]) - scrollY;
            if (rowTop > dirty.bottom()) {
                break;
            }
            const int rowBottom = _rowEnds[r] - scrollY;
            const QRect rowRect(0, rowTop, vpWidth, rowBottom - rowTop);
            if ((rowTop + scrollY) > lastContentY) {
                break;
            }

            paintRow(
                painter,
                rowRect,
                _allEntries[_filteredIndices[r]],
                static_cast<int>(r) == _highlightedRow,
                static_cast<int>(r) == _hoveredRow,
                badgeW,
                badgeH
            );
        }
    }

private:
    void invalidateFontMetrics()
    {
        _metricsValid = false;
    }

    void ensureFontMetrics() const
    {
        if (_metricsValid) {
            return;
        }
        _titleFont = font();
        _titleFont.setBold(true);

        _subFont = font();
        _subFont.setPointSizeF(std::max(7.5, _subFont.pointSizeF() * 0.88));

        _badgeFont = _subFont;
        _badgeFont.setBold(true);

        _fmTitle.emplace(_titleFont);
        _fmSub.emplace(_subFont);
        _fmBadge.emplace(_badgeFont);
        _metricsValid = true;
    }

    int rowHeightFor(const WorkbenchPickerEntry& entry) const
    {
        ensureFontMetrics();
        int textBlockH = _fmTitle->height();
        if (!entry.description.isEmpty()) {
            textBlockH += 3 + _fmSub->height();
        }
        if (!entry.cachedTabsSummary.isEmpty()) {
            textBlockH += 3 + _fmSub->height();
        }
        return std::max(40, textBlockH) + 18;
    }

    void rebuildFilter()
    {
        if (_scrollAnim->state() == QAbstractAnimation::Running) {
            _scrollAnim->stop();
        }
        _hoveredRow = -1;
        _filteredIndices.clear();
        for (std::size_t i = 0; i < _allEntries.size(); ++i) {
            const WorkbenchPickerEntry& e = _allEntries[i];
            if (_filter.isEmpty() || e.title.contains(_filter, Qt::CaseInsensitive)
                || e.workbenchId.contains(_filter, Qt::CaseInsensitive)) {
                _filteredIndices.push_back(i);
            }
        }
        rebuildRowGeometry();
        viewport()->update();
    }

    void rebuildRowGeometry()
    {
        _rowEnds.clear();
        _rowEnds.reserve(_filteredIndices.size());
        int y = 0;
        for (std::size_t idx : _filteredIndices) {
            y += rowHeightFor(_allEntries[idx]);
            _rowEnds.push_back(y);
        }
        updateScrollBarRange();
    }

    void updateScrollBarRange()
    {
        QScrollBar* sb = verticalScrollBar();
        if (!sb) {
            return;
        }
        const int vpH = std::max(1, viewport()->height());
        const int maxScroll = std::max(0, totalContentHeight() - vpH);
        sb->setPageStep(vpH);
        sb->setRange(0, maxScroll);
        _targetScrollY = std::clamp(_targetScrollY, 0, maxScroll);
    }

    QRect rowViewportRect(int row) const
    {
        if (row < 0 || row >= static_cast<int>(_rowEnds.size())) {
            return {};
        }
        const int scrollY = verticalScrollBar() ? verticalScrollBar()->value() : 0;
        const int top = (row == 0 ? 0 : _rowEnds[static_cast<std::size_t>(row - 1)]) - scrollY;
        const int bottom = _rowEnds[static_cast<std::size_t>(row)] - scrollY;
        return {0, top, viewport()->width(), bottom - top};
    }

    int rowAtViewportY(int viewportY) const
    {
        if (_rowEnds.empty() || viewportY < 0 || viewportY >= viewport()->height()) {
            return -1;
        }
        const int scrollY = verticalScrollBar() ? verticalScrollBar()->value() : 0;
        const int contentY = viewportY + scrollY;
        const auto it = std::upper_bound(_rowEnds.begin(), _rowEnds.end(), contentY);
        if (it == _rowEnds.end()) {
            return -1;
        }
        return static_cast<int>(std::distance(_rowEnds.begin(), it));
    }

    void ensureRowVisible(int row, bool centerInView)
    {
        QScrollBar* sb = verticalScrollBar();
        if (!sb || row < 0 || row >= static_cast<int>(_rowEnds.size())) {
            return;
        }
        if (_scrollAnim->state() == QAbstractAnimation::Running) {
            _scrollAnim->stop();
        }

        const int top = (row == 0) ? 0 : _rowEnds[static_cast<std::size_t>(row - 1)];
        const int bottom = _rowEnds[static_cast<std::size_t>(row)];
        const int vpH = std::max(1, viewport()->height());

        int target = sb->value();
        if (centerInView) {
            target = (top + bottom - vpH) / 2;
        }
        else if (top < target) {
            target = top;
        }
        else if (bottom > target + vpH) {
            target = bottom - vpH;
        }

        target = std::clamp(target, sb->minimum(), sb->maximum());
        _targetScrollY = target;
        sb->setValue(target);
    }

    void updateAccessibleRowDescription()
    {
        const WorkbenchPickerEntry* entry = entryAt(_highlightedRow);
        if (!entry) {
            setAccessibleDescription({});
            return;
        }
        QStringList parts {entry->title};
        if (entry->isCurrent) {
            parts << _currentBadgeText;
        }
        if (!entry->description.isEmpty()) {
            parts << entry->description;
        }
        if (!entry->cachedTabsSummary.isEmpty()) {
            parts << entry->cachedTabsSummary;
        }
        setAccessibleDescription(parts.join(QStringLiteral(", ")));
        if (QAccessible::isActive()) {
            QAccessibleEvent ev(this, QAccessible::Selection);
            QAccessible::updateAccessibility(&ev);
        }
    }

    void paintRow(
        QPainter& painter,
        const QRect& rowRect,
        const WorkbenchPickerEntry& entry,
        bool isSelected,
        bool isHovered,
        int badgeW,
        int badgeH
    ) const
    {
        const QColor accent = entry.accentColor.value_or(_theme.neutralAccent);
        const QRectF cardRect = QRectF(rowRect).adjusted(2.0, 2.0, -2.0, -2.0);

        if (isSelected || entry.isCurrent) {
            const double fillAlpha = isSelected ? 0.24 : 0.14;
            painter.setBrush(RibbonThemeColors::blend(_theme.popupBackground, accent, fillAlpha));
            QColor outline = accent;
            outline.setAlpha(isSelected ? 190 : 110);
            painter.setPen(QPen(outline, 1.0));
            painter.drawRoundedRect(cardRect, 6.0, 6.0);
        }
        else if (isHovered) {
            painter.setBrush(_theme.cardHoverBackground);
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(cardRect, 6.0, 6.0);
        }

        // Left vertical colored accent bar (Inspiration 3)
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent);
        const QRectF accentBar(
            cardRect.left() + 5.0,
            cardRect.top() + 7.0,
            3.5,
            std::max(12.0, cardRect.height() - 14.0)
        );
        painter.drawRoundedRect(accentBar, 1.75, 1.75);

        // Rounded icon tile
        constexpr int TileSize = 38;
        const QRectF tileRect(
            accentBar.right() + 9.0,
            cardRect.center().y() - TileSize * 0.5,
            TileSize,
            TileSize
        );
        painter.setBrush(RibbonThemeColors::blend(_theme.popupBackground, accent, 0.16));
        painter.setPen(Qt::NoPen);
        painter.drawRoundedRect(tileRect, 7.0, 7.0);

        const int iconX = static_cast<int>(std::lround(tileRect.center().x() - PopupIconExtent * 0.5));
        const int iconY = static_cast<int>(std::lround(tileRect.center().y() - PopupIconExtent * 0.5));
        if (!entry.cachedPixmap.isNull()) {
            painter.drawPixmap(iconX, iconY, entry.cachedPixmap);
        }
        else if (!entry.icon.isNull()) {
            entry.icon.paint(&painter, QRect(iconX, iconY, PopupIconExtent, PopupIconExtent));
        }

        // Text lines: Name (+ Current badge), Description, Cached tabs
        const int textLeft = static_cast<int>(std::lround(tileRect.right() + 11.0));
        const int textRight = static_cast<int>(std::lround(cardRect.right() - 10.0));
        const int availTextW = std::max(40, textRight - textLeft);

        int blockH = _fmTitle->height();
        if (!entry.description.isEmpty()) {
            blockH += 3 + _fmSub->height();
        }
        if (!entry.cachedTabsSummary.isEmpty()) {
            blockH += 3 + _fmSub->height();
        }

        int curY = static_cast<int>(std::lround(cardRect.center().y() - blockH * 0.5));

        const int maxTitleW = std::max(24, availTextW - (entry.isCurrent ? (badgeW + 8) : 0));
        const QString elidedTitle = _fmTitle->elidedText(entry.title, Qt::ElideRight, maxTitleW);

        painter.setFont(_titleFont);
        painter.setPen(_theme.textPrimary);
        const QRect titleRect(
            textLeft,
            curY,
            _fmTitle->horizontalAdvance(elidedTitle) + 2,
            _fmTitle->height()
        );
        painter.drawText(titleRect, Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);

        if (entry.isCurrent) {
            const QRectF badgeRect(
                titleRect.right() + 7.0,
                curY + (_fmTitle->height() - badgeH) * 0.5,
                badgeW,
                badgeH
            );
            painter.setPen(Qt::NoPen);
            painter.setBrush(accent);
            painter.drawRoundedRect(badgeRect, badgeH * 0.5, badgeH * 0.5);

            painter.setFont(_badgeFont);
            painter.setPen(
                entry.accentColor.has_value() ? RibbonThemeColors::contrastingText(accent)
                                              : _theme.neutralAccentText
            );
            painter.drawText(badgeRect, Qt::AlignCenter, _currentBadgeText);
        }

        curY += _fmTitle->height() + 3;

        if (!entry.description.isEmpty()) {
            painter.setFont(_subFont);
            painter.setPen(_theme.textMuted);
            const QString elidedDesc
                = _fmSub->elidedText(entry.description, Qt::ElideRight, availTextW);
            painter.drawText(
                QRect(textLeft, curY, availTextW, _fmSub->height()),
                Qt::AlignLeft | Qt::AlignVCenter,
                elidedDesc
            );
            curY += _fmSub->height() + 3;
        }

        if (!entry.cachedTabsSummary.isEmpty()) {
            painter.setFont(_subFont);
            painter.setPen(RibbonThemeColors::blend(_theme.popupBackground, _theme.textPrimary, 0.80));
            const QString elidedTabs
                = _fmSub->elidedText(entry.cachedTabsSummary, Qt::ElideRight, availTextW);
            painter.drawText(
                QRect(textLeft, curY, availTextW, _fmSub->height()),
                Qt::AlignLeft | Qt::AlignVCenter,
                elidedTabs
            );
        }
    }

    std::vector<WorkbenchPickerEntry> _allEntries;
    std::vector<std::size_t> _filteredIndices;
    std::vector<int> _rowEnds;
    QString _filter;
    QString _currentBadgeText {QStringLiteral("Current")};
    RibbonThemeColors _theme;

    int _highlightedRow {-1};
    int _hoveredRow {-1};
    int _targetScrollY {0};
    bool _animatingScroll {false};
    QVariantAnimation* _scrollAnim {nullptr};

    mutable bool _metricsValid {false};
    mutable QFont _titleFont;
    mutable QFont _subFont;
    mutable QFont _badgeFont;
    mutable std::optional<QFontMetrics> _fmTitle;
    mutable std::optional<QFontMetrics> _fmSub;
    mutable std::optional<QFontMetrics> _fmBadge;
};

}  // namespace

namespace Detail
{

class WorkbenchPickerPopup final: public QFrame
{
public:
    explicit WorkbenchPickerPopup(WorkbenchPicker* owner)
        : QFrame(owner, Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint)
        , _owner(owner)
    {
        setObjectName(QStringLiteral("ModernWorkbenchPopup"));
        setAttribute(Qt::WA_NoMouseReplay, true);

        auto* rootLayout = new QVBoxLayout(this);
        rootLayout->setContentsMargins(10, 10, 10, 10);
        rootLayout->setSpacing(6);

        auto* headerRow = new QHBoxLayout();
        headerRow->setContentsMargins(4, 0, 2, 0);
        headerRow->setSpacing(8);

        _headerLabel = new QLabel(this);
        _headerLabel->setObjectName(QStringLiteral("ModernWorkbenchHeaderLabel"));
        headerRow->addWidget(_headerLabel);

        _filterEdit = new QLineEdit(this);
        _filterEdit->setObjectName(QStringLiteral("ModernWorkbenchFilter"));
        _filterEdit->setClearButtonEnabled(true);
        _filterEdit->installEventFilter(this);
        headerRow->addWidget(_filterEdit, 1);

        rootLayout->addLayout(headerRow);

        _listArea = new WorkbenchListArea(this);
        _listArea->installEventFilter(this);
        _listArea->onRowActivated = [this](int row) {
            activateRow(row);
        };
        rootLayout->addWidget(_listArea, 1);

        refreshTheme();
        retranslateTexts();

        connect(_filterEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
            _listArea->setFilter(text);
            selectPreferredRow(false);
            updatePopupHeight();
        });
    }

    void refreshTheme()
    {
        _cachedTheme = RibbonThemeColors::resolve(this);
        QPalette headerPal = _headerLabel->palette();
        headerPal.setColor(QPalette::WindowText, _cachedTheme.textMuted);
        _headerLabel->setPalette(headerPal);
        _listArea->setTheme(_cachedTheme);
        update();
    }

    void retranslateTexts()
    {
        const QString wbWord = QCoreApplication::translate("Gui::Shell", "Workbench");
        _headerLabel->setText(wbWord.toUpper());
        QFont hf = font();
        hf.setBold(true);
        hf.setPointSizeF(std::max(7.5, hf.pointSizeF() * 0.85));
        _headerLabel->setFont(hf);

        _filterEdit->setPlaceholderText(
            QCoreApplication::translate("Gui::Shell", "Filter workbenches…")
        );
        _filterEdit->setAccessibleName(QCoreApplication::translate("Gui::Shell", "Filter workbenches"));
        _listArea->setAccessibleName(QCoreApplication::translate("Gui::Shell", "Workbenches"));
        _listArea->refreshTranslations();
    }

    void openAt(const QPoint& globalTopLeft)
    {
        refreshTheme();
        retranslateTexts();
        _listArea->setEntries(_owner->buildPopupEntries());
        _filterEdit->clear();
        _listArea->setFilter({});
        updatePopupHeight();

        QPoint pos = globalTopLeft;
        if (QScreen* screen = QGuiApplication::screenAt(globalTopLeft)) {
            const QRect avail = screen->availableGeometry();
            if (pos.x() + width() > avail.right()) {
                pos.setX(std::max(avail.left(), avail.right() - width()));
            }
            if (pos.y() + height() > avail.bottom()) {
                pos.setY(std::max(avail.top(), avail.bottom() - height()));
            }
        }

        move(pos);
        show();
        selectPreferredRow(true);
        _filterEdit->setFocus(Qt::PopupFocusReason);
    }

    void setFilterText(const QString& text)
    {
        _filterEdit->setText(text);
    }

    int visibleCount() const
    {
        return _listArea->rowCount();
    }

    const WorkbenchPickerEntry* visibleEntryAt(int row) const
    {
        return _listArea->entryAt(row);
    }

    int highlightedRow() const
    {
        return _listArea->highlightedRow();
    }

    bool activateHighlighted()
    {
        return activateRow(highlightedRow());
    }

protected:
    void paintEvent(QPaintEvent* event) override
    {
        Q_UNUSED(event);
        QPainter painter(this);
        painter.fillRect(rect(), _cachedTheme.popupBackground);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(_cachedTheme.borderColor, 1.0));
        painter.drawRoundedRect(bounds, 6.0, 6.0);
    }

    void changeEvent(QEvent* event) override
    {
        if (event->type() == QEvent::StyleChange || event->type() == QEvent::PaletteChange) {
            refreshTheme();
        }
        else if (event->type() == QEvent::LanguageChange) {
            retranslateTexts();
        }
        QFrame::changeEvent(event);
    }

    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if ((watched == _filterEdit || watched == _listArea) && event->type() == QEvent::KeyPress) {
            auto* keyEvent = static_cast<QKeyEvent*>(event);
            switch (keyEvent->key()) {
                case Qt::Key_Down:
                    moveHighlight(1);
                    return true;
                case Qt::Key_Up:
                    moveHighlight(-1);
                    return true;
                case Qt::Key_PageDown:
                    moveHighlight(5);
                    return true;
                case Qt::Key_PageUp:
                    moveHighlight(-5);
                    return true;
                case Qt::Key_Return:
                case Qt::Key_Enter:
                    activateHighlighted();
                    return true;
                case Qt::Key_Escape:
                    close();
                    if (_owner) {
                        _owner->setFocus(Qt::PopupFocusReason);
                    }
                    return true;
                default:
                    break;
            }
        }
        return QFrame::eventFilter(watched, event);
    }

    void hideEvent(QHideEvent* event) override
    {
        if (_owner) {
            _owner->update();
        }
        QFrame::hideEvent(event);
    }

private:
    void selectPreferredRow(bool centerInView)
    {
        const int row = _listArea->currentWorkbenchRow();
        _listArea->setHighlightedRow(row, centerInView);
    }

    void moveHighlight(int delta)
    {
        const int count = _listArea->rowCount();
        if (count <= 0) {
            return;
        }
        const int current = highlightedRow() >= 0 ? highlightedRow() : 0;
        _listArea->setHighlightedRow(std::clamp(current + delta, 0, count - 1), false);
    }

    bool activateRow(int row)
    {
        const WorkbenchPickerEntry* entry = _listArea->entryAt(row);
        if (!entry) {
            return false;
        }
        QPointer<QAction> targetAction = entry->action;
        const QString wbId = entry->workbenchId;
        close();

        if (targetAction) {
            targetAction->trigger();
            return true;
        }
        if (Application::Instance && !wbId.isEmpty()) {
            const QByteArray utf8 = wbId.toUtf8();
            Application::Instance->activateWorkbench(utf8.constData());
            return true;
        }
        return false;
    }

    void updatePopupHeight()
    {
        const int listHeight = _listArea->totalContentHeight() + 8;
        const int headerHeight = std::max(28, _filterEdit->sizeHint().height()) + 28;
        const int totalH = std::clamp(headerHeight + listHeight, 120, PopupMaxHeight);
        setFixedSize(PopupWidth, totalH);
    }

    QPointer<WorkbenchPicker> _owner;
    QLabel* _headerLabel {nullptr};
    QLineEdit* _filterEdit {nullptr};
    WorkbenchListArea* _listArea {nullptr};
    RibbonThemeColors _cachedTheme;
};

}  // namespace Detail

WorkbenchPicker::WorkbenchPicker(QWidget* parent)
    : QAbstractButton(parent)
{
    setObjectName(QStringLiteral("ModernWorkbenchButton"));
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);

    loadPersistedCachedTabs();
    bindWorkbenchGroup();
    syncActiveWorkbench();

    connect(this, &QAbstractButton::clicked, this, &WorkbenchPicker::togglePopup);
    if (MainWindow* mw = getMainWindow()) {
        connect(mw, &MainWindow::workbenchActivated, this, &WorkbenchPicker::syncActiveWorkbench);
    }
}

WorkbenchPicker::~WorkbenchPicker()
{
    delete _popup.data();
}

void WorkbenchPicker::setBaseIconExtent(int baseIconPx)
{
    const int clamped = std::max(16, baseIconPx);
    if (_baseIconPx == clamped) {
        return;
    }
    _baseIconPx = clamped;
    updateGeometry();
    update();
}

void WorkbenchPicker::bindWorkbenchGroup()
{
    if (_groupBound || !Application::Instance) {
        return;
    }

    Command* cmd = Application::Instance->commandManager().getCommandByName("Std_Workbench");
    if (!cmd) {
        return;
    }

    _wbGroup = qobject_cast<WorkbenchGroup*>(cmd->getAction());
    if (!_wbGroup) {
        return;
    }

    _groupBound = true;
    connect(_wbGroup, &WorkbenchGroup::workbenchListRefreshed, this, [this](const QList<QAction*>&) {
        syncActiveWorkbench();
    });
    if (QActionGroup* group = _wbGroup->groupAction()) {
        connect(group, &QActionGroup::triggered, this, [this](QAction* act) {
            syncActiveWorkbench(act ? act->objectName() : QString());
        });
    }
}

void WorkbenchPicker::loadPersistedCachedTabs()
{
    auto& userParam = App::GetApplication().GetUserParameter();
    if (!userParam.HasGroup("BaseApp")) {
        return;
    }
    ParameterGrp::handle hBase = userParam.GetGroup("BaseApp");
    if (!hBase->HasGroup("Preferences")) {
        return;
    }
    ParameterGrp::handle hPrefs = hBase->GetGroup("Preferences");
    if (!hPrefs->HasGroup("Shells")) {
        return;
    }
    ParameterGrp::handle hShells = hPrefs->GetGroup("Shells");
    if (!hShells->HasGroup("Modern")) {
        return;
    }
    ParameterGrp::handle hModern = hShells->GetGroup("Modern");
    if (!hModern->HasGroup("UI")) {
        return;
    }
    ParameterGrp::handle hUi = hModern->GetGroup("UI");
    if (!hUi->HasGroup("CachedTabs")) {
        return;
    }

    ParameterGrp::handle hCached = hUi->GetGroup("CachedTabs");
    for (const auto& [key, rawValue] : hCached->GetASCIIMap()) {
        const QString wbName = QString::fromUtf8(key.c_str());
        const QString joined = QString::fromUtf8(rawValue.c_str());
        const QStringList parts = joined.split(u'\n', Qt::SkipEmptyParts);
        if (!wbName.isEmpty() && !parts.isEmpty()) {
            _cachedTabsByWorkbench[wbName] = parts;
        }
    }
}

void WorkbenchPicker::persistCachedTabs(const QString& workbenchName, const QStringList& tabTitles)
{
    if (workbenchName.isEmpty() || tabTitles.isEmpty()) {
        return;
    }

    ParameterGrp::handle hCached = App::GetApplication().GetUserParameter().GetGroup(
        CachedTabsParamPath
    );
    const QByteArray keyUtf8 = workbenchName.toUtf8();
    const QByteArray valUtf8 = tabTitles.join(u'\n').toUtf8();
    if (hCached->GetASCII(keyUtf8.constData(), "") != valUtf8.toStdString()) {
        hCached->SetASCII(keyUtf8.constData(), valUtf8.constData());
    }
}

void WorkbenchPicker::recordCachedWorkbenchTabs(const QString& workbenchName, const QStringList& tabTitles)
{
    if (workbenchName.isEmpty() || tabTitles.isEmpty()) {
        return;
    }

    QStringList cleaned;
    cleaned.reserve(tabTitles.size());
    for (const QString& t : tabTitles) {
        const QString c = t.trimmed();
        if (!c.isEmpty() && !cleaned.contains(c)) {
            cleaned.push_back(c);
        }
    }
    if (cleaned.isEmpty()) {
        return;
    }

    const auto it = _cachedTabsByWorkbench.find(workbenchName);
    if (it != _cachedTabsByWorkbench.end() && it->second == cleaned) {
        return;
    }

    _cachedTabsByWorkbench[workbenchName] = cleaned;
    persistCachedTabs(workbenchName, cleaned);
}

QString WorkbenchPicker::cachedTabsSummary(const QString& workbenchName) const
{
    const auto it = _cachedTabsByWorkbench.find(workbenchName);
    if (it == _cachedTabsByWorkbench.end() || it->second.isEmpty()) {
        return {};
    }
    return it->second.join(QStringLiteral(" \u00B7 "));
}

void WorkbenchPicker::syncActiveWorkbench(const QString& workbenchName)
{
    bindWorkbenchGroup();

    QString wbName = workbenchName;
    if (wbName.isEmpty()) {
        if (const Workbench* wb = WorkbenchManager::instance()->active()) {
            wbName = QString::fromStdString(wb->name());
        }
    }

    QString title;
    QIcon icon;
    if (Application::Instance && !wbName.isEmpty()) {
        title = ShellModelBuilder::cleanMenuTitle(Application::Instance->workbenchMenuText(wbName));
        const QPixmap px = Application::Instance->workbenchIcon(wbName);
        if (!px.isNull()) {
            icon = QIcon(px);
        }
    }

    if ((title.isEmpty() || title == QStringLiteral("<none>")) && !wbName.isEmpty()) {
        title = (wbName == QStringLiteral("NoneWorkbench"))
            ? QCoreApplication::translate("Gui::Shell", "Start")
            : wbName;
    }
    if (title.isEmpty()) {
        title = QCoreApplication::translate("Gui::Shell", "Workbench");
    }
    if (icon.isNull()) {
        icon = QApplication::windowIcon();
    }

    const bool changed = (_activeWorkbenchName != wbName || _activeWorkbenchTitle != title);
    _activeWorkbenchName = wbName;
    _activeWorkbenchTitle = title;
    _activeWorkbenchIcon = icon;

    setText(_activeWorkbenchTitle);
    setAccessibleName(
        QCoreApplication::translate("Gui::Shell", "%1 Workbench").arg(_activeWorkbenchTitle)
    );
    setToolTip(QCoreApplication::translate("Gui::Shell", "Switches the active workbench"));

    if (changed) {
        updateGeometry();
    }
    update();
}

void WorkbenchPicker::setActiveAccentColor(std::optional<QColor> color)
{
    if (_activeAccentColor == color) {
        return;
    }
    _activeAccentColor = color;
    update();
}

std::vector<WorkbenchPickerEntry> WorkbenchPicker::buildPopupEntries() const
{
    const_cast<WorkbenchPicker*>(this)->bindWorkbenchGroup();

    std::vector<WorkbenchPickerEntry> entries;
    if (!_wbGroup) {
        return entries;
    }

    QString activeWb = _activeWorkbenchName;
    if (activeWb.isEmpty()) {
        if (const Workbench* wb = WorkbenchManager::instance()->active()) {
            activeWb = QString::fromStdString(wb->name());
        }
    }

    const double dpr = devicePixelRatioF();

    auto makeEntry = [&](QAction* act) -> WorkbenchPickerEntry {
        WorkbenchPickerEntry entry;
        entry.action = act;
        entry.workbenchId = act->objectName();
        entry.title = ShellModelBuilder::cleanMenuTitle(act->text());
        if (entry.title.isEmpty()) {
            entry.title = entry.workbenchId;
        }
        const QString tip = act->toolTip().trimmed();
        if (!tip.isEmpty() && tip.compare(entry.title, Qt::CaseInsensitive) != 0) {
            entry.description = tip;
        }
        entry.cachedTabsSummary = cachedTabsSummary(entry.workbenchId);
        entry.icon = act->icon().isNull() ? QApplication::windowIcon() : act->icon();
        entry.cachedPixmap = renderCrispIconPixmap(entry.icon, PopupIconExtent, dpr);
        entry.isCurrent = (!activeWb.isEmpty() && entry.workbenchId == activeWb) || act->isChecked();
        return entry;
    };

    bool foundActive = false;
    for (QAction* act : _wbGroup->getEnabledWbActions()) {
        if (!act) {
            continue;
        }
        if (act->text() == QStringLiteral("<none>") && act->objectName() != activeWb) {
            continue;
        }
        WorkbenchPickerEntry entry = makeEntry(act);
        foundActive = foundActive || entry.isCurrent;
        entries.push_back(std::move(entry));
    }

    if (!foundActive && !activeWb.isEmpty() && activeWb != QStringLiteral("NoneWorkbench")) {
        for (QAction* act : _wbGroup->getDisabledWbActions()) {
            if (act && act->objectName() == activeWb) {
                entries.insert(entries.begin(), makeEntry(act));
                break;
            }
        }
    }

    return entries;
}

Detail::WorkbenchPickerPopup* WorkbenchPicker::ensurePopup()
{
    if (!_popup) {
        _popup = new Detail::WorkbenchPickerPopup(this);
    }
    return _popup.data();
}

void WorkbenchPicker::togglePopup()
{
    if (isPopupVisible()) {
        closePopup();
    }
    else {
        openPopup();
    }
}

void WorkbenchPicker::openPopup()
{
    Detail::WorkbenchPickerPopup* popup = ensurePopup();
    const QPoint globalPos = mapToGlobal(QPoint(0, height() + 4));
    popup->openAt(globalPos);
    update();
}

void WorkbenchPicker::closePopup()
{
    if (_popup) {
        _popup->close();
    }
}

bool WorkbenchPicker::isPopupVisible() const
{
    return _popup && _popup->isVisible();
}

void WorkbenchPicker::setFilterText(const QString& text)
{
    ensurePopup()->setFilterText(text);
}

int WorkbenchPicker::visibleWorkbenchCount() const
{
    return _popup ? _popup->visibleCount() : 0;
}

QString WorkbenchPicker::visibleWorkbenchIdAt(int row) const
{
    if (!_popup) {
        return {};
    }
    const WorkbenchPickerEntry* entry = _popup->visibleEntryAt(row);
    return entry ? entry->workbenchId : QString();
}

QString WorkbenchPicker::visibleWorkbenchTabsAt(int row) const
{
    if (!_popup) {
        return {};
    }
    const WorkbenchPickerEntry* entry = _popup->visibleEntryAt(row);
    return entry ? entry->cachedTabsSummary : QString();
}

bool WorkbenchPicker::isVisibleWorkbenchCurrentAt(int row) const
{
    if (!_popup) {
        return false;
    }
    const WorkbenchPickerEntry* entry = _popup->visibleEntryAt(row);
    return entry && entry->isCurrent;
}

int WorkbenchPicker::highlightedRow() const
{
    return _popup ? _popup->highlightedRow() : -1;
}

bool WorkbenchPicker::activateHighlightedWorkbench()
{
    return _popup && _popup->activateHighlighted();
}

QSize WorkbenchPicker::sizeHint() const
{
    QFont titleFont = font();
    titleFont.setBold(true);
    QFont captionFont = font();
    captionFont.setPointSizeF(std::max(7.5, captionFont.pointSizeF() * 0.86));

    const QFontMetrics fmTitle(titleFont);
    const QFontMetrics fmCaption(captionFont);

    const QString captionWord = QCoreApplication::translate("Gui::Shell", "Workbench");
    const int titleW = fmTitle.horizontalAdvance(_activeWorkbenchTitle) + ButtonHorizontalPad * 2;
    const int captionW = fmCaption.horizontalAdvance(captionWord) + 12 + ButtonHorizontalPad * 2;
    const int naturalW = std::clamp(std::max(titleW, captionW), ButtonMinWidth, ButtonMaxWidth);

    const int largeIcon = std::max(24, (_baseIconPx * 5) / 4);
    const int naturalH = largeIcon + fmTitle.height() + fmCaption.height() + 26;
    return {naturalW, naturalH};
}

QSize WorkbenchPicker::minimumSizeHint() const
{
    return {ButtonMinWidth, sizeHint().height()};
}

void WorkbenchPicker::paintEvent(QPaintEvent* event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const RibbonThemeColors theme = RibbonThemeColors::resolve(this);
    const QColor accent = _activeAccentColor.value_or(theme.neutralAccent);
    const bool open = isPopupVisible();
    const bool hovered = underMouse() || isDown();

    const QRectF card = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    if (open) {
        painter.setBrush(RibbonThemeColors::blend(theme.cardBackground, accent, 0.18));
        painter.setPen(QPen(accent, 1.2));
    }
    else {
        painter.setBrush(hovered ? theme.cardHoverBackground : theme.cardBackground);
        painter.setPen(QPen(theme.borderColor, 1.0));
    }
    painter.drawRoundedRect(card, 6.0, 6.0);

    // Top horizontal accent bar (Inspirations 1-3)
    painter.setPen(Qt::NoPen);
    painter.setBrush(accent);
    const QRectF topBar(card.left() + 10.0, card.top() + 0.5, std::max(16.0, card.width() - 20.0), 3.0);
    painter.drawRoundedRect(topBar, 1.5, 1.5);

    if (hasFocus()) {
        painter.setPen(QPen(accent, 1.0, Qt::DotLine));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(card.adjusted(2.5, 2.5, -2.5, -2.5), 4.5, 4.5);
    }

    QFont titleFont = font();
    titleFont.setBold(true);
    QFont captionFont = font();
    captionFont.setPointSizeF(std::max(7.5, captionFont.pointSizeF() * 0.86));

    const QFontMetrics fmTitle(titleFont);
    const QFontMetrics fmCaption(captionFont);

    const int iconPx = std::max(24, (_baseIconPx * 5) / 4);
    const int availTextW = std::max(32, width() - 12);
    const bool needsTwoLines = fmTitle.horizontalAdvance(_activeWorkbenchTitle) > availTextW
        && _activeWorkbenchTitle.contains(u' ');
    const int titleBlockH = needsTwoLines ? (fmTitle.lineSpacing() * 2) : fmTitle.height();
    const int totalContentH = iconPx + 6 + titleBlockH + 2 + fmCaption.height();
    int curY = std::max(7, (height() - totalContentH) / 2);

    if (!_activeWorkbenchIcon.isNull()) {
        const QRect iconRect((width() - iconPx) / 2, curY, iconPx, iconPx);
        _activeWorkbenchIcon.paint(&painter, iconRect);
    }
    curY += iconPx + 6;

    painter.setFont(titleFont);
    painter.setPen(theme.textPrimary);
    const QRect titleRect(6, curY, availTextW, titleBlockH);
    if (needsTwoLines) {
        painter.drawText(
            titleRect,
            Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
            _activeWorkbenchTitle
        );
    }
    else {
        const QString elided = fmTitle.elidedText(_activeWorkbenchTitle, Qt::ElideRight, availTextW);
        painter.drawText(titleRect, Qt::AlignCenter, elided);
    }
    curY += titleBlockH + 2;

    const QString captionWord = QCoreApplication::translate("Gui::Shell", "Workbench");
    const int maxCapW = std::max(20, availTextW - 10);
    const QString elidedCap = fmCaption.elidedText(captionWord, Qt::ElideRight, maxCapW);
    const int capTextW = fmCaption.horizontalAdvance(elidedCap);
    const int capGroupW = capTextW + 10;
    const int capStartX = std::max(4, (width() - capGroupW) / 2);

    painter.setFont(captionFont);
    painter.setPen(theme.textMuted);
    const QRect capRect(capStartX, curY, capTextW + 2, fmCaption.height());
    painter.drawText(capRect, Qt::AlignLeft | Qt::AlignVCenter, elidedCap);

    paintDownChevron(
        painter,
        QPointF(capStartX + capTextW + 6.5, curY + fmCaption.height() * 0.55),
        theme.textMuted
    );
}

void WorkbenchPicker::changeEvent(QEvent* event)
{
    if (event->type() == QEvent::LanguageChange) {
        syncActiveWorkbench();
    }
    else if (
        event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange
        || event->type() == QEvent::PaletteChange
    ) {
        updateGeometry();
        update();
    }
    QAbstractButton::changeEvent(event);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void WorkbenchPicker::enterEvent(QEnterEvent* event)
#else
void WorkbenchPicker::enterEvent(QEvent* event)
#endif
{
    update();
    QAbstractButton::enterEvent(event);
}

void WorkbenchPicker::leaveEvent(QEvent* event)
{
    update();
    QAbstractButton::leaveEvent(event);
}

}  // namespace Gui
