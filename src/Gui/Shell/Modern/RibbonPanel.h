// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <optional>
#include <unordered_map>
#include <vector>

#include <QColor>
#include <QIcon>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QToolBar>

#include <FCGlobal.h>

#include "Shell/Modern/ShellModel.h"

class QAbstractButton;
class QAction;
class QActionEvent;
class QEvent;
class QMenu;
class QPaintEvent;
class QResizeEvent;
class QWidget;

namespace Gui
{

enum class RibbonPanelDisplayMode : int
{
    Large = 0,
    Small = 1,
    IconOnly = 2,
    Collapsed = 3,
};

struct GuiExport RibbonPanelWidthHints
{
    int large = 0;
    int small = 0;
    int iconOnly = 0;
    int collapsed = 0;

    int widthFor(RibbonPanelDisplayMode mode) const
    {
        switch (mode) {
            case RibbonPanelDisplayMode::Large:
                return large;
            case RibbonPanelDisplayMode::Small:
                return small;
            case RibbonPanelDisplayMode::IconOnly:
                return iconOnly;
            case RibbonPanelDisplayMode::Collapsed:
                return collapsed;
        }
        return large;
    }
};

/**
 * Pure progressive right-to-left 3-stage ribbon collapse solver (Spec §4.4):
 *   Stage 1: Large -> Small (right-to-left)
 *   Stage 2: -> IconOnly (right-to-left)
 *   Stage 3: -> Collapsed panel overflow dropdown (right-to-left)
 */
GuiExport std::vector<RibbonPanelDisplayMode> solveRibbonCollapseModes(
    const std::vector<RibbonPanelWidthHints>& hints,
    int availableWidth,
    int spacing = 0
);

/**
 * One tool group panel inside a ribbon tab.
 *
 * Subclasses QToolBar (named "ShellPanel:<name>") so CommandManager::addTo()
 * creates genuine QToolBar action widgets (ActionGroup split buttons, Undo/Redo
 * dropdowns, and QWidgetActions). Displays tool buttons without a footer group
 * caption, and uses a compact QAbstractButton collapsed tile (not QToolButton)
 * only in Stage-3 ultra-narrow window overflow so ActionGroup::addTo()'s
 * findChildren<QToolButton*>().constLast() lookup remains invariant.
 */
class GuiExport RibbonPanel: public QToolBar
{
    Q_OBJECT
    Q_PROPERTY(QString panelLabel READ panelLabel)
    Q_PROPERTY(QString sourceToolbar READ sourceToolbar)
    Q_PROPERTY(int displayModeInt READ displayModeInt)
    Q_PROPERTY(bool panelMenuOpen READ isPanelMenuOpen)

public:
    explicit RibbonPanel(const QString& panelObjectKey, QWidget* parent = nullptr);
    ~RibbonPanel() override = default;

    void applyPanelModel(
        const PanelModel& model,
        const QString& fallbackLabel,
        int baseIconPx,
        const std::unordered_map<QString, QToolBar*>& liveBarsByName
    );

    void setPanelLabel(const QString& label, const QString& fallbackLabel = {});
    const QString& panelLabel() const
    {
        return _panelLabel;
    }

    const QString& sourceToolbar() const
    {
        return _sourceToolbar;
    }

    const std::vector<PanelItem>& panelItems() const
    {
        return _items;
    }

    void setBaseIconExtent(int baseIconPx);
    int baseIconExtent() const
    {
        return _baseIconPx;
    }

    void setShowLeadingDivider(bool show);
    bool showLeadingDivider() const
    {
        return _showLeadingDivider;
    }

    void setShowTrailingDivider(bool show);
    bool showTrailingDivider() const
    {
        return _showTrailingDivider;
    }

    void setAccentColor(std::optional<QColor> color);
    std::optional<QColor> accentColor() const
    {
        return _accentColor;
    }

    void setDisplayMode(RibbonPanelDisplayMode mode);
    RibbonPanelDisplayMode displayMode() const
    {
        return _displayMode;
    }

    int displayModeInt() const
    {
        return static_cast<int>(_displayMode);
    }

    RibbonPanelWidthHints widthHints() const;
    QSize sizeHintForMode(RibbonPanelDisplayMode mode) const;
    static int canonicalPanelHeight(int baseIconPx, const QFont& font);

    void populatePanelMenu(QMenu* menu) const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

public Q_SLOTS:
    QMenu* createPanelMenu(QWidget* parent = nullptr) const;
    void openPanelMenu();
    void closePanelMenu();
    bool isPanelMenuOpen() const;

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void actionEvent(QActionEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    struct ModeLayoutMetrics
    {
        QSize panelSize;
        std::vector<QSize> widgetSizes;
    };

    void rebuildActions(
        const std::vector<PanelItem>& items,
        const std::unordered_map<QString, QToolBar*>& liveBarsByName
    );
    void applyButtonStyleForMode(RibbonPanelDisplayMode mode);
    void ensureSizeCache() const;
    void invalidateSizeCache();
    void layoutChildren();
    QIcon representativeIcon() const;
    QString effectiveCollapsedLabel() const;

    QString _sourceToolbar;
    QString _panelLabel;
    QString _fallbackLabel;
    std::vector<PanelItem> _items;
    std::vector<QPointer<QAction>> _resolvedForeignActions;
    std::vector<QPointer<QWidget>> _actionWidgets;

    QAbstractButton* _collapsedButton {nullptr};
    QPointer<QMenu> _activeMenu;

    int _baseIconPx {24};
    RibbonPanelDisplayMode _displayMode {RibbonPanelDisplayMode::Large};
    bool _showLeadingDivider {false};
    bool _showTrailingDivider {true};
    bool _populating {false};
    mutable bool _measuringCache {false};
    std::optional<QColor> _accentColor;

    mutable bool _sizeCacheValid {false};
    mutable ModeLayoutMetrics _largeMetrics;
    mutable ModeLayoutMetrics _smallMetrics;
    mutable ModeLayoutMetrics _iconOnlyMetrics;
    mutable QSize _collapsedSize;
};

}  // namespace Gui
