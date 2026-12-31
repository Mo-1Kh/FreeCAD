// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <optional>
#include <vector>

#include <QColor>
#include <QRect>
#include <QSize>
#include <QString>
#include <QWidget>

#include <FCGlobal.h>

class QEvent;
class QKeyEvent;
class QMouseEvent;
class QPaintEvent;
class QResizeEvent;
class QWheelEvent;

namespace Gui
{

struct RibbonTabItem
{
    QString id;
    QString title;
    bool isContextual = false;
    bool isShared = false;
    std::optional<QColor> accentColor;

    bool operator==(const RibbonTabItem&) const = default;
};

/**
 * Custom-painted tool-group tab bar for the Modern ribbon UI.
 *
 * Uses palette / StyleParameters colors without per-widget stylesheets, measures
 * tab widths with bold font metrics to avoid active-tab layout shift, supports
 * overflow scrolling, keyboard navigation, and accessibility announcements.
 */
class GuiExport RibbonTabBar: public QWidget
{
    Q_OBJECT
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentIndexChanged)
    Q_PROPERTY(int count READ tabCount)
    Q_PROPERTY(QString currentTabId READ currentTabId)

public:
    explicit RibbonTabBar(QWidget* parent = nullptr);
    ~RibbonTabBar() override;

    void setTabs(const std::vector<RibbonTabItem>& tabs, int preferredIndex = -1);
    const std::vector<RibbonTabItem>& tabs() const
    {
        return _tabs;
    }

    int tabCount() const
    {
        return static_cast<int>(_tabs.size());
    }

    int currentIndex() const
    {
        return _currentIndex;
    }

    QString currentTabId() const;
    int indexOfTabId(const QString& id) const;
    QRect tabRect(int index) const;
    void setWhatsThisNavigationActive(bool active);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

public Q_SLOTS:
    void setCurrentIndex(int index);
    QString tabIdAt(int index) const;
    QString tabTitleAt(int index) const;

Q_SIGNALS:
    void currentIndexChanged(int index);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    enum class ScrollButton
    {
        None,
        Left,
        Right,
    };

    void rebuildLayoutCache() const;
    void invalidateLayoutCache();
    void clampScrollOffset();
    void ensureTabVisible(int index);
    void updateAccessibilityState();
    bool handleLeftPress(const QPoint& pos);

    int totalContentWidth() const;
    int viewportRightEdge() const;
    bool hasOverflow() const;
    QRect leftScrollButtonRect() const;
    QRect rightScrollButtonRect() const;
    int hitTestTab(const QPoint& pos) const;
    ScrollButton hitTestScrollButton(const QPoint& pos) const;

    std::vector<RibbonTabItem> _tabs;
    int _currentIndex {-1};
    int _hoveredIndex {-1};
    ScrollButton _hoveredScroll {ScrollButton::None};
    int _scrollOffset {0};
    bool _whatsThisFilterInstalled {false};
    bool _swallowNextWhatsThisRelease {false};

    mutable bool _layoutValid {false};
    mutable std::vector<QRect> _unscrolledRects;
    mutable int _sharedDividerX {-1};
    mutable int _cachedHeight {30};
    mutable int _totalWidth {0};
};

}  // namespace Gui
