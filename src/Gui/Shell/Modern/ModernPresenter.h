// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#pragma once

#include <set>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <fastsignals/signal.h>

#include <QObject>
#include <QPointer>
#include <QString>

#include <FCGlobal.h>

#include "Shell/Modern/ShellModel.h"
#include "ToolBarPresenter.h"

class QEvent;
class QToolBar;

namespace Gui
{

class MainWindow;
class RibbonWidget;
class ToolBar;

struct ModernShellDiagnostics
{
    int rebuildCount = 0;
    std::vector<QString> widgetFallbackToolbars;
    std::vector<QString> directShowToolbars;
};

/**
 * Modern shell toolbar presenter (projection engine + Ribbon UI).
 *
 * Parks managed Gui::ToolBar instances (preserving their object names and
 * _fc_action_widget_ mirrors), persists logical visibility under
 * BaseApp/Preferences/Shells/Modern/<group>, observes live toolbar/menu/title
 * changes with single-turn event coalescing, un-parks widget-bearing fallback
 * toolbars classic-style (G6), and projects the derived ShellModel into
 * RibbonWidget.
 */
class GuiExport ModernToolBarPresenter: public QObject, public ToolBarPresenter
{
    Q_OBJECT

public:
    explicit ModernToolBarPresenter(MainWindow* mainWindow);
    ~ModernToolBarPresenter() override;

    void install();

    void setToolBarVisible(QToolBar* toolbar, bool visible) override;
    bool isToolBarVisible(const QToolBar* toolbar) const override;
    ParameterGrp::handle layoutGroup(LayoutGroup group) const override;

    QToolBar* hostToolBar() const
    {
        return _hostToolBar;
    }

    RibbonWidget* ribbonWidget() const;

    void ensureModelUpToDate();

    const ShellModel& currentModel() const
    {
        return _currentModel;
    }

    const ModernShellDiagnostics& diagnostics() const
    {
        return _diagnostics;
    }

    static const std::set<QString>& standardToolbarNames();
    static ShellModel buildLiveModel(
        const MainWindow* mainWindow,
        const std::set<QString>& standardNames = standardToolbarNames()
    );

    fastsignals::signal<void()> signalModelChanged;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private Q_SLOTS:
    void onQueuedRebuild();

private:
    struct ActionSignature
    {
        bool isSeparator = false;
        bool hasDefaultWidget = false;
        QString dataCommand;
        QString foreignText;

        bool operator==(const ActionSignature&) const = default;
    };

    static ActionSignature computeActionSignature(const QAction* action);
    void trackActionSignature(QAction* action);
    void observeManagedToolBars();
    void observeToolBar(ToolBar* toolbar);
    void scheduleRebuild();
    void rebuildNow();
    void logWidgetFallbackOnce(const QString& toolbarName);
    void logDirectShowOnce(const QString& toolbarName);

    QPointer<MainWindow> _mainWindow;
    QPointer<QToolBar> _hostToolBar;
    QPointer<RibbonWidget> _ribbonWidget;

    std::unordered_map<const QToolBar*, bool> _logicalVisibility;
    std::unordered_map<const QAction*, ActionSignature> _actionSignatures;
    std::unordered_set<QToolBar*> _observedToolBars;
    std::unordered_set<QToolBar*> _dirtyToolBars;
    std::unordered_set<QToolBar*> _fallbackToolBars;
    std::unordered_set<QToolBar*> _externallyShownToolBars;
    std::set<QString> _loggedWidgetFallbacks;
    std::set<QString> _loggedDirectShows;

    ShellModel _currentModel;
    ModernShellDiagnostics _diagnostics;

    fastsignals::scoped_connection _connSetupFinished;
    bool _rebuildQueued {false};
    bool _hasBuiltModel {false};
    bool _updatingPhysicalVisibility {false};
};

}  // namespace Gui
