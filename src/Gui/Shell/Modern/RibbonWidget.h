// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <list>
#include <unordered_map>
#include <vector>

#include <QPointer>
#include <QSize>
#include <QString>
#include <QWidget>

#include <FCGlobal.h>

#include "Shell/Modern/ShellModel.h"

class QEvent;
class QPaintEvent;
class QResizeEvent;
class QToolBar;

namespace Gui
{

class MainWindow;
class RibbonPanel;
class RibbonTabBar;
class WorkbenchPicker;

namespace Detail
{
class RibbonTabPage;
}

/**
 * Top non-movable Modern ribbon widget (Spec §4.1-4.4, §8):
 *   WorkbenchPicker | (RibbonTabBar / active RibbonTabPage).
 *
 * Implements tab/panel diff-apply, lazy tab materialization (only the selected
 * tab builds its RibbonPanel widgets until another tab is shown), and a
 * 3-workbench LRU page cache so switching back reuses live widgets.
 */
class GuiExport RibbonWidget: public QWidget
{
    Q_OBJECT
    Q_PROPERTY(int cachedWorkbenchCount READ cachedWorkbenchCount)
    Q_PROPERTY(int materializedTabCount READ materializedTabCount)

public:
    static constexpr std::size_t MaxCachedWorkbenches = 3;

    explicit RibbonWidget(MainWindow* mainWindow, QWidget* parent = nullptr);
    ~RibbonWidget() override;

    void applyModel(
        const ShellModel& model,
        const std::unordered_map<QString, QToolBar*>& liveBarsByName
    );

    WorkbenchPicker* workbenchPicker() const
    {
        return _workbenchPicker;
    }

    RibbonTabBar* tabBar() const
    {
        return _tabBar;
    }

    RibbonPanel* whatsThisPanel() const
    {
        return _whatsThisPanel;
    }

    int cachedWorkbenchCount() const
    {
        return static_cast<int>(_lruWorkbenches.size());
    }

    int materializedTabCount() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

public Q_SLOTS:
    bool isWorkbenchCached(const QString& workbenchName) const;
    bool isTabMaterialized(int tabIndex) const;
    QWidget* activeTabPage() const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;

private Q_SLOTS:
    void onTabBarIndexChanged(int index);

private:
    struct TabSlot
    {
        TabModel model;
        QPointer<Detail::RibbonTabPage> page;
        bool dirty = true;
    };

    struct WorkbenchCacheEntry
    {
        QString workbenchKey;
        std::vector<TabSlot> tabs;
        QString selectedTabId;
        QString preContextualTabId;
        bool hadContextualTabs = false;
    };

    WorkbenchCacheEntry& touchWorkbenchEntry(const QString& workbenchKey);
    static void destroyEntryPages(WorkbenchCacheEntry& entry);
    void showMaterializedTab(
        WorkbenchCacheEntry& entry,
        int tabIndex,
        const std::unordered_map<QString, QToolBar*>& liveBarsByName
    );
    std::unordered_map<QString, QToolBar*> collectLiveBarsByName() const;
    int currentBaseIconExtent() const;
    void updatePanelAreaFixedHeight();
    void applyWhatsThisModel(
        bool hasWhatsThis,
        const QString& label,
        const std::unordered_map<QString, QToolBar*>& liveBarsByName
    );
    void updateWhatsThisDisplayMode();
    QString loadPersistedSelectedTab(const QString& workbenchKey) const;
    void persistSelectedTab(const QString& workbenchKey, const QString& tabId) const;

    QPointer<MainWindow> _mainWindow;
    WorkbenchPicker* _workbenchPicker {nullptr};
    RibbonTabBar* _tabBar {nullptr};
    QWidget* _panelRow {nullptr};
    QWidget* _panelArea {nullptr};
    RibbonPanel* _whatsThisPanel {nullptr};
    QPointer<Detail::RibbonTabPage> _visiblePage;

    std::list<WorkbenchCacheEntry> _lruWorkbenches;
    QString _activeWorkbenchKey;
    int _lastBaseIconPx {24};
};

}  // namespace Gui
