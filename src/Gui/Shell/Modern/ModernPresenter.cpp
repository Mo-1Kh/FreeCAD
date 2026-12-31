// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <memory>

#include <QAction>
#include <QActionEvent>
#include <QChildEvent>
#include <QCoreApplication>
#include <QEvent>
#include <QLayout>
#include <QMenu>
#include <QMenuBar>
#include <QMetaObject>
#include <QStatusBar>
#include <QToolBar>
#include <QWidget>
#include <QWidgetAction>

#include <Base/Console.h>
#include <Base/Exception.h>
#include <Base/Tools.h>

#include "Action.h"
#include "Application.h"
#include "Command.h"
#include "MainWindow.h"
#include "Shell/Modern/ModernPresenter.h"
#include "Shell/Modern/RibbonWidget.h"
#include "Shell/Modern/ShellModelBuilder.h"
#include "Shell/ShellManager.h"
#include "Shell/ToolbarSnapshot.h"
#include "ToolBarAreaWidget.h"
#include "ToolBarManager.h"
#include "Workbench.h"
#include "WorkbenchManager.h"

using namespace Gui;

namespace
{

bool isManagedCandidate(const MainWindow* mainWindow, const ToolBar* bar)
{
    if (!mainWindow || !bar) {
        return false;
    }
    QWidget* parent = bar->parentWidget();
    if (!parent) {
        return false;
    }
    if (auto* sb = mainWindow->findChild<QStatusBar*>(QString(), Qt::FindDirectChildrenOnly);
        sb && parent == sb) {
        return false;
    }
    return parent == mainWindow || qobject_cast<ToolBarAreaWidget*>(parent) != nullptr;
}

QString resolveLeafActionCommandName(const QAction* act, const CommandManager& cmdMgr)
{
    if (!act) {
        return {};
    }

    auto isRegistered = [&cmdMgr](const QByteArray& name) {
        return !name.isEmpty() && cmdMgr.getCommandByName(name.constData()) != nullptr;
    };

    const QByteArray fromData = act->data().toString().toLatin1();
    if (isRegistered(fromData)) {
        return QString::fromLatin1(fromData);
    }

    const QByteArray fromProp = act->property("CommandName").toByteArray();
    if (isRegistered(fromProp)) {
        return QString::fromLatin1(fromProp);
    }

    const QByteArray fromObjName = act->objectName().toLatin1();
    if (isRegistered(fromObjName)) {
        return QString::fromLatin1(fromObjName);
    }

    return {};
}

MenuNodeSnapshot snapshotMenuRecursive(const QMenu* menu, const CommandManager& cmdMgr)
{
    MenuNodeSnapshot node;
    if (!menu) {
        return node;
    }

    const QAction* menuAct = menu->menuAction();
    node.title = menu->title().isEmpty() ? (menuAct ? menuAct->text() : QString()) : menu->title();

    if (menuAct) {
        const QByteArray menuCmd = menuAct->data().toString().toLatin1();
        if (!menuCmd.isEmpty() && cmdMgr.getCommandByName(menuCmd.constData()) != nullptr) {
            node.commands.push_back(QString::fromLatin1(menuCmd));
        }
    }

    for (const QAction* act : menu->actions()) {
        if (!act || act->isSeparator()) {
            continue;
        }
        if (const QMenu* sub = act->menu()) {
            node.submenus.push_back(snapshotMenuRecursive(sub, cmdMgr));
        }
        else {
            const QString cmdName = resolveLeafActionCommandName(act, cmdMgr);
            if (!cmdName.isEmpty()) {
                node.commands.push_back(cmdName);
            }
        }
    }

    return node;
}

std::vector<MenuNodeSnapshot> snapshotMenuBar(const MainWindow* mainWindow)
{
    std::vector<MenuNodeSnapshot> menus;
    if (!mainWindow || !Application::Instance) {
        return menus;
    }

    auto* menuBar = mainWindow->findChild<QMenuBar*>(QString(), Qt::FindDirectChildrenOnly);
    if (!menuBar) {
        return menus;
    }

    const CommandManager& cmdMgr = Application::Instance->commandManager();
    for (const QAction* act : menuBar->actions()) {
        if (!act || act->isSeparator() || !act->isVisible()) {
            continue;
        }
        if (const QMenu* menu = act->menu()) {
            menus.push_back(snapshotMenuRecursive(menu, cmdMgr));
        }
    }

    return menus;
}

QString ownCommandMenuText(const Command* cmd)
{
    if (!cmd) {
        return {};
    }

    QString text;
    if (const char* rawText = cmd->getMenuText(); rawText && rawText[0] != '\0') {
        if (dynamic_cast<const MacroCommand*>(cmd)) {
            text = QString::fromUtf8(rawText);
        }
        else if (
            dynamic_cast<const PythonCommand*>(cmd) || dynamic_cast<const PythonGroupCommand*>(cmd)
        ) {
            text = QCoreApplication::translate(cmd->getName(), rawText);
        }
        else {
            text = QCoreApplication::translate(cmd->className(), rawText);
        }
    }

    if (text.isEmpty()) {
        text = Action::commandMenuText(cmd);
    }
    return Action::cleanTitle(text);
}

std::unordered_map<QString, CommandInfoSnapshot> snapshotCommandInfos(
    const std::vector<ToolbarSnapshot>& toolbars
)
{
    std::unordered_map<QString, CommandInfoSnapshot> infos;
    if (!Application::Instance) {
        return infos;
    }

    const CommandManager& cmdMgr = Application::Instance->commandManager();
    for (const ToolbarSnapshot& bar : toolbars) {
        for (const ToolbarEntrySnapshot& entry : bar.entries) {
            if (entry.kind != ToolbarEntrySnapshot::Kind::Command || entry.commandName.isEmpty()
                || infos.contains(entry.commandName)) {
                continue;
            }

            const QByteArray nameLatin1 = entry.commandName.toLatin1();
            const Command* cmd = cmdMgr.getCommandByName(nameLatin1.constData());
            if (!cmd) {
                continue;
            }

            CommandInfoSnapshot info;
            info.menuText = ownCommandMenuText(cmd);

            const auto* groupCmd = dynamic_cast<const GroupCommand*>(cmd);
            const auto* pyGroupCmd = dynamic_cast<const PythonGroupCommand*>(cmd);
            const auto* actionGroup = qobject_cast<const ActionGroup*>(cmd->getAction());
            info.isGroupCommand
                = (groupCmd != nullptr || pyGroupCmd != nullptr || actionGroup != nullptr);

            if (actionGroup) {
                for (const QAction* subAct : actionGroup->actions()) {
                    if (!subAct || subAct->isSeparator()) {
                        continue;
                    }
                    const QString childName = resolveLeafActionCommandName(subAct, cmdMgr);
                    if (!childName.isEmpty()) {
                        info.childCommands.push_back(childName);
                    }
                }
            }
            else if (groupCmd) {
                for (int idx = 0; const Command* child = groupCmd->getCommand(idx); ++idx) {
                    if (child->getName()) {
                        info.childCommands.push_back(QString::fromLatin1(child->getName()));
                    }
                }
            }

            infos.emplace(entry.commandName, std::move(info));
        }
    }

    return infos;
}

}  // namespace

ModernToolBarPresenter::ModernToolBarPresenter(MainWindow* mainWindow)
    : QObject(nullptr)
    , _mainWindow(mainWindow)
{}

ModernToolBarPresenter::~ModernToolBarPresenter()
{
    if (_mainWindow) {
        _mainWindow->removeEventFilter(this);
    }
    for (QToolBar* bar : _observedToolBars) {
        if (bar) {
            bar->removeEventFilter(this);
        }
    }
    if (_hostToolBar) {
        if (_mainWindow) {
            _mainWindow->removeToolBar(_hostToolBar);
        }
        delete _hostToolBar;
    }
}

RibbonWidget* ModernToolBarPresenter::ribbonWidget() const
{
    return _ribbonWidget;
}

const std::set<QString>& ModernToolBarPresenter::standardToolbarNames()
{
    static const std::set<QString> names = []() {
        struct StdToolBarProbe: public StdWorkbench
        {
            using StdWorkbench::setupToolBars;
        };

        std::set<QString> result;
        StdToolBarProbe stdWb;
        std::unique_ptr<ToolBarItem> root(stdWb.setupToolBars());
        if (root) {
            for (const ToolBarItem* item : root->getItems()) {
                if (item && !item->command().empty()) {
                    result.insert(QString::fromStdString(item->command()));
                }
            }
        }
        return result;
    }();
    return names;
}

ShellModel ModernToolBarPresenter::buildLiveModel(
    const MainWindow* mainWindow,
    const std::set<QString>& standardNames
)
{
    ShellModelBuildInput input;
    if (const Workbench* wb = WorkbenchManager::instance()->active()) {
        input.workbenchName = QString::fromStdString(wb->name());
        if (Application::Instance && !input.workbenchName.isEmpty()) {
            input.workbenchTitle = Application::Instance->workbenchMenuText(input.workbenchName);
        }
    }

    input.toolbars = ToolBarManager::getInstance()->toolbarSnapshots();
    input.standardToolbarNames = standardNames;
    input.menus = snapshotMenuBar(mainWindow);
    input.commandInfos = snapshotCommandInfos(input.toolbars);
    input.viewSharedTabTitle = QCoreApplication::translate("Workbench", "View");
    input.toolsSharedTabTitle = QCoreApplication::translate("Workbench", "&Tools");

    return ShellModelBuilder::build(input);
}

void ModernToolBarPresenter::install()
{
    if (!_mainWindow) {
        throw Base::RuntimeError("Cannot install Modern shell presenter without MainWindow");
    }

    // Fault-injection hook used by TestUiShellRecovery startup recovery tests.
    if (qEnvironmentVariableIntValue("FC_SHELL_TEST_FAIL_INSTALL") != 0) {
        throw Base::RuntimeError("Injected Modern shell installation failure");
    }

    _hostToolBar = new QToolBar(_mainWindow);
    _hostToolBar->setObjectName(QStringLiteral("ModernShellHost"));
    _hostToolBar->setWindowTitle(QCoreApplication::translate("Gui::Shell", "Modern Shell"));
    _hostToolBar->setMovable(false);
    _hostToolBar->setFloatable(false);
    _hostToolBar->setContextMenuPolicy(Qt::PreventContextMenu);
    _hostToolBar->setContentsMargins(0, 0, 0, 0);
    if (QLayout* hostLayout = _hostToolBar->layout()) {
        hostLayout->setContentsMargins(0, 0, 0, 0);
        hostLayout->setSpacing(0);
    }
    if (QAction* toggle = _hostToolBar->toggleViewAction()) {
        toggle->setVisible(false);
    }

    _ribbonWidget = new RibbonWidget(_mainWindow, _hostToolBar);
    _hostToolBar->addWidget(_ribbonWidget);

    _mainWindow->addToolBar(Qt::TopToolBarArea, _hostToolBar);
    _mainWindow->addToolBarBreak(Qt::TopToolBarArea);
    _hostToolBar->show();

    _mainWindow->installEventFilter(this);
    observeManagedToolBars();

    // Queue rebuild on signalSetupFinished rather than rebuilding synchronously inside
    // ToolBarManager::setup(), because Workbench::activate() sets up QMenuBar after toolbars.
    _connSetupFinished = ToolBarManager::getInstance()->signalSetupFinished.connect([this]() {
        observeManagedToolBars();
        scheduleRebuild();
    });
}

ModernToolBarPresenter::ActionSignature ModernToolBarPresenter::computeActionSignature(
    const QAction* action
)
{
    ActionSignature sig;
    if (!action) {
        return sig;
    }

    sig.isSeparator = action->isSeparator();
    if (const auto* wa = qobject_cast<const QWidgetAction*>(action)) {
        sig.hasDefaultWidget = (wa->defaultWidget() != nullptr);
    }
    sig.dataCommand = action->data().toString();

    const QByteArray latin1 = sig.dataCommand.toLatin1();
    const bool isRegisteredCommand = !latin1.isEmpty() && Application::Instance
        && Application::Instance->commandManager().getCommandByName(latin1.constData()) != nullptr;
    if (!sig.isSeparator && !isRegisteredCommand) {
        sig.foreignText = action->text();
    }
    return sig;
}

void ModernToolBarPresenter::trackActionSignature(QAction* action)
{
    if (!action) {
        return;
    }

    const bool isNew = !_actionSignatures.contains(action);
    _actionSignatures[action] = computeActionSignature(action);
    if (isNew) {
        connect(action, &QObject::destroyed, this, [this, action]() {
            _actionSignatures.erase(action);
        });
    }
}

void ModernToolBarPresenter::observeManagedToolBars()
{
    if (!_mainWindow) {
        return;
    }

    const QList<ToolBar*> bars = _mainWindow->findChildren<ToolBar*>();
    for (ToolBar* bar : bars) {
        if (isManagedCandidate(_mainWindow, bar)) {
            observeToolBar(bar);
        }
    }
}

void ModernToolBarPresenter::observeToolBar(ToolBar* toolbar)
{
    if (!toolbar || toolbar == _hostToolBar || _observedToolBars.contains(toolbar)) {
        return;
    }

    _observedToolBars.insert(toolbar);
    toolbar->installEventFilter(this);

    for (QAction* act : toolbar->actions()) {
        trackActionSignature(act);
    }

    // If a managed Gui::ToolBar was created at runtime outside ToolBarManager::setup()
    // (for example via DlgCustomToolbarsImp::addCustomToolbar), initialize its logical
    // visibility and park it immediately so it projects into Modern tabs.
    if (!_logicalVisibility.contains(toolbar) && !ToolBarManager::getInstance()->isSettingUp()) {
        _logicalVisibility[toolbar] = true;
        Base::StateLocker lock(_updatingPhysicalVisibility);
        toolbar->hide();
    }

    connect(toolbar, &QObject::destroyed, this, [this, toolbar]() {
        _observedToolBars.erase(toolbar);
        _logicalVisibility.erase(toolbar);
        _dirtyToolBars.erase(toolbar);
        _fallbackToolBars.erase(toolbar);
        _externallyShownToolBars.erase(toolbar);
        if (!ToolBarManager::getInstance()->isSettingUp()) {
            scheduleRebuild();
        }
    });

    connect(toolbar, &QWidget::windowTitleChanged, this, [this, toolbar](const QString&) {
        _dirtyToolBars.insert(toolbar);
        if (!ToolBarManager::getInstance()->isSettingUp()) {
            scheduleRebuild();
        }
    });

    connect(toolbar, &QObject::objectNameChanged, this, [this, toolbar](const QString&) {
        _dirtyToolBars.insert(toolbar);
        if (!ToolBarManager::getInstance()->isSettingUp()) {
            scheduleRebuild();
        }
    });

    if (QAction* toggle = toolbar->toggleViewAction()) {
        connect(toggle, &QAction::visibleChanged, this, [this, toolbar]() {
            _dirtyToolBars.insert(toolbar);
            if (!ToolBarManager::getInstance()->isSettingUp()) {
                scheduleRebuild();
            }
        });
    }
}

bool ModernToolBarPresenter::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == _mainWindow) {
        if (event->type() == QEvent::ChildAdded) {
            auto* childEvent = static_cast<QChildEvent*>(event);
            if (auto* bar = qobject_cast<ToolBar*>(childEvent->child())) {
                if (isManagedCandidate(_mainWindow, bar)) {
                    observeToolBar(bar);
                    if (!ToolBarManager::getInstance()->isSettingUp()) {
                        scheduleRebuild();
                    }
                }
            }
        }
        else if (
            event->type() == QEvent::LanguageChange && !ToolBarManager::getInstance()->isSettingUp()
        ) {
            scheduleRebuild();
        }
        return QObject::eventFilter(watched, event);
    }

    if (auto* bar = qobject_cast<QToolBar*>(watched); bar && _observedToolBars.contains(bar)) {
        switch (event->type()) {
            case QEvent::ActionAdded: {
                auto* actionEvent = static_cast<QActionEvent*>(event);
                trackActionSignature(actionEvent->action());
                if (!ToolBarManager::getInstance()->isSettingUp() && !_updatingPhysicalVisibility) {
                    _dirtyToolBars.insert(bar);
                    scheduleRebuild();
                }
                break;
            }
            case QEvent::ActionRemoved:
                if (!ToolBarManager::getInstance()->isSettingUp() && !_updatingPhysicalVisibility) {
                    _dirtyToolBars.insert(bar);
                    scheduleRebuild();
                }
                break;
            case QEvent::ActionChanged: {
                auto* actionEvent = static_cast<QActionEvent*>(event);
                QAction* act = actionEvent->action();
                const ActionSignature newSig = computeActionSignature(act);
                const auto sigIt = _actionSignatures.find(act);
                const bool structuralChange
                    = (sigIt == _actionSignatures.end() || !(sigIt->second == newSig));
                trackActionSignature(act);
                if (structuralChange && !ToolBarManager::getInstance()->isSettingUp()
                    && !_updatingPhysicalVisibility) {
                    _dirtyToolBars.insert(bar);
                    scheduleRebuild();
                }
                break;
            }
            case QEvent::ShowToParent:
                if (!_updatingPhysicalVisibility && !ToolBarManager::getInstance()->isSettingUp()
                    && !_fallbackToolBars.contains(bar)) {
                    _externallyShownToolBars.insert(bar);
                    const QString name = bar->objectName().isEmpty() ? bar->windowTitle()
                                                                     : bar->objectName();
                    logDirectShowOnce(name);
                }
                break;
            default:
                break;
        }
    }

    return QObject::eventFilter(watched, event);
}

void ModernToolBarPresenter::setToolBarVisible(QToolBar* toolbar, bool visible)
{
    if (!toolbar) {
        return;
    }

    if (auto* fcBar = qobject_cast<ToolBar*>(toolbar)) {
        observeToolBar(fcBar);
    }
    else if (!_logicalVisibility.contains(toolbar)) {
        connect(toolbar, &QObject::destroyed, this, [this, toolbar]() {
            _logicalVisibility.erase(toolbar);
            _fallbackToolBars.erase(toolbar);
            _externallyShownToolBars.erase(toolbar);
        });
    }

    _externallyShownToolBars.erase(toolbar);

    const auto it = _logicalVisibility.find(toolbar);
    const bool changed = (it == _logicalVisibility.end() || it->second != visible);
    _logicalVisibility[toolbar] = visible;

    {
        Base::StateLocker lock(_updatingPhysicalVisibility);
        if (visible && _fallbackToolBars.contains(toolbar)) {
            toolbar->setVisible(true);
        }
        else {
            // Unconditionally call hide() so Qt::WA_WState_ExplicitShowHide is set even on
            // newly constructed QToolBars whose isHidden() is initially true.
            toolbar->hide();
        }
    }

    if (_hostToolBar && _hostToolBar->isHidden()) {
        _hostToolBar->setVisible(true);
    }

    if (changed && !ToolBarManager::getInstance()->isSettingUp()) {
        scheduleRebuild();
    }
}

bool ModernToolBarPresenter::isToolBarVisible(const QToolBar* toolbar) const
{
    if (!toolbar) {
        return false;
    }

    const auto it = _logicalVisibility.find(toolbar);
    return it != _logicalVisibility.end() ? it->second : false;
}

ParameterGrp::handle ModernToolBarPresenter::layoutGroup(LayoutGroup group) const
{
    return ShellManager::instance()->modernLayoutGroup(group);
}

void ModernToolBarPresenter::ensureModelUpToDate()
{
    if (_rebuildQueued || !_hasBuiltModel) {
        _rebuildQueued = false;
        rebuildNow();
    }
}

void ModernToolBarPresenter::scheduleRebuild()
{
    if (_rebuildQueued) {
        return;
    }
    _rebuildQueued = true;
    QMetaObject::invokeMethod(this, &ModernToolBarPresenter::onQueuedRebuild, Qt::QueuedConnection);
}

void ModernToolBarPresenter::onQueuedRebuild()
{
    if (!_rebuildQueued) {
        return;
    }
    _rebuildQueued = false;
    rebuildNow();
}

void ModernToolBarPresenter::logWidgetFallbackOnce(const QString& toolbarName)
{
    if (toolbarName.isEmpty() || !_loggedWidgetFallbacks.insert(toolbarName).second) {
        return;
    }
    _diagnostics.widgetFallbackToolbars.push_back(toolbarName);
    Base::Console().log(
        "Modern UI shell: toolbar '{}' contains a widget action; falling back to classic toolbar "
        "display.\n",
        toolbarName.toStdString()
    );
}

void ModernToolBarPresenter::logDirectShowOnce(const QString& toolbarName)
{
    if (toolbarName.isEmpty() || !_loggedDirectShows.insert(toolbarName).second) {
        return;
    }
    _diagnostics.directShowToolbars.push_back(toolbarName);
    Base::Console().log(
        "Modern UI shell: parked toolbar '{}' was shown directly outside ToolBarManager; allowing "
        "classic display.\n",
        toolbarName.toStdString()
    );
}

void ModernToolBarPresenter::rebuildNow()
{
    if (!_mainWindow) {
        return;
    }

    observeManagedToolBars();
    _dirtyToolBars.clear();

    std::unordered_map<QString, QToolBar*> liveBarsByName;
    for (ToolBar* bar : _mainWindow->findChildren<ToolBar*>()) {
        if (isManagedCandidate(_mainWindow, bar)) {
            for (QAction* act : bar->actions()) {
                trackActionSignature(act);
            }
            if (!bar->objectName().isEmpty()) {
                liveBarsByName.emplace(bar->objectName(), bar);
            }
        }
    }

    ShellModel nextModel = buildLiveModel(_mainWindow, standardToolbarNames());
    const bool modelChanged = (!_hasBuiltModel || !(nextModel == _currentModel));
    _currentModel = std::move(nextModel);
    _hasBuiltModel = true;
    ++_diagnostics.rebuildCount;

    std::unordered_set<QToolBar*> newFallbacks;
    for (const QString& fallbackName : _currentModel.fallbackToolbars) {
        logWidgetFallbackOnce(fallbackName);
        if (const auto it = liveBarsByName.find(fallbackName); it != liveBarsByName.end()) {
            newFallbacks.insert(it->second);
        }
    }
    const bool fallbacksChanged = (newFallbacks != _fallbackToolBars);
    _fallbackToolBars = std::move(newFallbacks);

    {
        Base::StateLocker lock(_updatingPhysicalVisibility);
        for (QToolBar* fbBar : _fallbackToolBars) {
            if (fbBar) {
                fbBar->setVisible(true);
            }
        }
        for (const auto& [bar, logicalVisible] : _logicalVisibility) {
            Q_UNUSED(logicalVisible);
            auto* mutableBar = const_cast<QToolBar*>(bar);
            if (mutableBar && !_fallbackToolBars.contains(mutableBar)
                && !_externallyShownToolBars.contains(mutableBar)) {
                mutableBar->hide();
            }
        }
    }

    if (_ribbonWidget) {
        if (_hostToolBar && _hostToolBar->isHidden()) {
            _hostToolBar->setVisible(true);
        }
        if (modelChanged || fallbacksChanged) {
            _ribbonWidget->applyModel(_currentModel, liveBarsByName);
        }
    }
    signalModelChanged();
}
