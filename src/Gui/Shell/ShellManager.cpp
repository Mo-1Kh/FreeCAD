// SPDX-License-Identifier: LGPL-2.1-or-later
// SPDX-FileNotice: Part of the FreeCAD project.

#include <boost/algorithm/string/predicate.hpp>

#include <QCoreApplication>
#include <QGuiApplication>
#include <QMenuBar>
#include <QMessageBox>
#include <QStatusBar>
#include <QToolBar>

#include <App/Application.h>
#include <App/SafeMode.h>
#include <Base/Console.h>
#include <Base/Exception.h>

#include "Application.h"
#include "DockWindowManager.h"
#include "MainWindow.h"
#include "OverlayManager.h"
#include "Shell/Modern/ModernPresenter.h"
#include "Shell/ShellManager.h"
#include "Shell/ShellSwitchButton.h"
#include "ToolBarManager.h"
#include "ToolBarPresenter.h"
#include "Utilities.h"

using namespace Gui;

namespace
{
constexpr const char* BaseAppGroupName = "BaseApp";
constexpr const char* PreferencesGroupName = "Preferences";
constexpr const char* ShellsGroupName = "Shells";
constexpr const char* ShellsPath = "BaseApp/Preferences/Shells";
constexpr const char* ModernShellPath = "BaseApp/Preferences/Shells/Modern";
constexpr const char* ActiveKey = "Active";
constexpr const char* StartupPendingKey = "StartupPending";

ParameterGrp::handle findExistingShellsGroup()
{
    auto& userParam = App::GetApplication().GetUserParameter();
    if (!userParam.HasGroup(BaseAppGroupName)) {
        return {};
    }
    ParameterGrp::handle hBase = userParam.GetGroup(BaseAppGroupName);
    if (!hBase->HasGroup(PreferencesGroupName)) {
        return {};
    }
    ParameterGrp::handle hPrefs = hBase->GetGroup(PreferencesGroupName);
    if (!hPrefs->HasGroup(ShellsGroupName)) {
        return {};
    }
    return hPrefs->GetGroup(ShellsGroupName);
}
}  // namespace

ShellManager* ShellManager::_instance = nullptr;

ShellManager* ShellManager::instance()
{
    if (!_instance) {
        _instance = new ShellManager();
    }
    return _instance;
}

void ShellManager::destruct()
{
    delete _instance;
    _instance = nullptr;
}

std::vector<std::string> ShellManager::availableShells() const
{
    return {ClassicShellId, ModernShellId};
}

std::string ShellManager::normalizeShellId(const std::string& shellId) const
{
    if (boost::iequals(shellId, ClassicShellId)) {
        return ClassicShellId;
    }
    if (boost::iequals(shellId, ModernShellId)) {
        return ModernShellId;
    }
    return {};
}

std::string ShellManager::configuredShellId() const
{
    ParameterGrp::handle hShells = findExistingShellsGroup();
    if (!hShells.isValid()) {
        return ClassicShellId;
    }
    const std::string normalized = normalizeShellId(hShells->GetASCII(ActiveKey, ClassicShellId));
    return normalized.empty() ? std::string(ClassicShellId) : normalized;
}

bool ShellManager::setConfiguredShell(const std::string& shellId)
{
    const std::string normalized = normalizeShellId(shellId);
    if (normalized.empty()) {
        return false;
    }

    ParameterGrp::handle hShells = App::GetApplication().GetUserParameter().GetGroup(ShellsPath);
    hShells->SetASCII(ActiveKey, normalized.c_str());
    if (normalized == ClassicShellId) {
        hShells->RemoveBool(StartupPendingKey);
    }
    flushUserParameters();
    return true;
}

void ShellManager::resolveStartupShell()
{
    if (_resolved) {
        return;
    }
    _resolved = true;

    // Safe mode always forces Classic regardless of preferences or CLI flags.
    if (SafeMode::SafeModeEnabled()) {
        _activeShellId = ClassicShellId;
        return;
    }

    // Session-only CLI override: --ui-shell <name>
    const auto& cfg = App::Application::Config();
    if (const auto it = cfg.find("UIShell"); it != cfg.end() && !it->second.empty()) {
        _cliOverrideActive = true;
        const std::string normalized = normalizeShellId(it->second);
        if (normalized.empty()) {
            Base::Console().warning(
                "Unknown UI shell '{}' passed to --ui-shell; falling back to Classic.\n",
                it->second
            );
            _fallbackReason = FallbackReason::UnknownShell;
            _activeShellId = ClassicShellId;
        }
        else {
            _activeShellId = normalized;
        }
        return;
    }

    // Read persistent preference without creating BaseApp/Preferences/Shells on untouched profiles.
    ParameterGrp::handle hShells = findExistingShellsGroup();
    if (!hShells.isValid()) {
        _activeShellId = ClassicShellId;
        return;
    }
    if (hShells->GetBool(StartupPendingKey, false)) {
        hShells->RemoveBool(StartupPendingKey);
        hShells->SetASCII(ActiveKey, ClassicShellId);
        flushUserParameters();

        Base::Console().warning(
            "Previous UI shell startup did not complete; falling back to Classic shell.\n"
        );
        _fallbackReason = FallbackReason::CrashSentinel;
        _activeShellId = ClassicShellId;
        return;
    }

    const std::string stored = hShells->GetASCII(ActiveKey, ClassicShellId);
    const std::string normalized = normalizeShellId(stored);
    if (normalized.empty()) {
        Base::Console().warning(
            "Unknown UI shell '{}' in preferences; falling back to Classic.\n",
            stored
        );
        _fallbackReason = FallbackReason::UnknownShell;
        _activeShellId = ClassicShellId;
        return;
    }

    _activeShellId = normalized;
}

void ShellManager::installForMainWindow(MainWindow* mainWindow)
{
    resolveStartupShell();
    if (!mainWindow) {
        return;
    }

    auto syncSwitchButtons = [mainWindow]() {
        if (auto* mb = mainWindow->menuBar(); mb && mb->isNativeMenuBar()) {
            if (auto* sb = mainWindow->statusBar();
                sb && !sb->findChild<ShellSwitchButton*>(QStringLiteral("SwitchUiShellButton"))) {
                auto* sbBtn = new ShellSwitchButton(sb);
                mainWindow->addStatusBarItem(
                    sbBtn,
                    {.id = "shellSwitchButton",
                     .title = {},
                     .slot = StatusBarSlot::Right,
                     .order = 950,
                     .persistentVisibility = false}
                );
                sbBtn->show();
            }
        }
        for (auto* btn : mainWindow->findChildren<ShellSwitchButton*>()) {
            btn->refreshState();
        }
    };

    if (isClassicActive()) {
        syncSwitchButtons();
        return;
    }

    if (!SafeMode::SafeModeEnabled() && !_cliOverrideActive) {
        ParameterGrp::handle hShells = App::GetApplication().GetUserParameter().GetGroup(ShellsPath);
        hShells->SetBool(StartupPendingKey, true);
        _sentinelArmed = true;
        flushUserParameters();
    }

    try {
        if (_activeShellId == ModernShellId) {
            auto presenter = std::make_unique<ModernToolBarPresenter>(mainWindow);
            presenter->install();
            ToolBarManager::getInstance()->setPresenter(std::move(presenter));
        }
    }
    catch (const Base::Exception& e) {
        Base::Console().error(
            "Failed to install '{}' UI shell ({}); falling back to Classic.\n",
            _activeShellId,
            e.what()
        );
        _fallbackReason = FallbackReason::InstallException;
        fallbackToClassic(mainWindow);
    }
    catch (const std::exception& e) {
        Base::Console().error(
            "Failed to install '{}' UI shell ({}); falling back to Classic.\n",
            _activeShellId,
            e.what()
        );
        _fallbackReason = FallbackReason::InstallException;
        fallbackToClassic(mainWindow);
    }
    catch (...) {
        Base::Console().error(
            "Failed to install '{}' UI shell (unknown exception); falling back to Classic.\n",
            _activeShellId
        );
        _fallbackReason = FallbackReason::InstallException;
        fallbackToClassic(mainWindow);
    }

    syncSwitchButtons();
}

void ShellManager::fallbackToClassic(MainWindow* mainWindow)
{
    _activeShellId = ClassicShellId;

    if (mainWindow) {
        if (auto* host = mainWindow->findChild<QToolBar*>(
                QStringLiteral("ModernShellHost"),
                Qt::FindDirectChildrenOnly
            )) {
            mainWindow->removeToolBar(host);
            delete host;
        }
    }

    ToolBarManager::getInstance()->setPresenter(std::make_unique<ClassicToolBarPresenter>());
    DockWindowManager::instance()->updateParameterGroup();
    OverlayManager::instance()->updateParameterGroup();

    if (mainWindow) {
        for (auto* btn : mainWindow->findChildren<ShellSwitchButton*>()) {
            btn->refreshState();
        }
    }

    if (_sentinelArmed) {
        _sentinelArmed = false;
        ParameterGrp::handle hShells = App::GetApplication().GetUserParameter().GetGroup(ShellsPath);
        hShells->RemoveBool(StartupPendingKey);
        flushUserParameters();
    }
}

void ShellManager::markStartupComplete()
{
    if (!_sentinelArmed) {
        return;
    }

    _sentinelArmed = false;
    ParameterGrp::handle hShells = App::GetApplication().GetUserParameter().GetGroup(ShellsPath);
    hShells->RemoveBool(StartupPendingKey);
    flushUserParameters();
}

void ShellManager::notifyFallbackIfInteractive(QWidget* parent)
{
    if (_fallbackReason == FallbackReason::None || _fallbackNotified) {
        return;
    }
    _fallbackNotified = true;

    if (Gui::isInternalGuiTestRun() || Application::hiddenMainWindow()
        || SafeMode::SafeModeEnabled()) {
        return;
    }

    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal")) {
        return;
    }

    const char* titleText = QT_TRANSLATE_NOOP("Gui::Shell", "UI Shell Recovery");
    const char* bodyText = QT_TRANSLATE_NOOP(
        "Gui::Shell",
        "FreeCAD started with the Classic interface because the selected UI shell did not finish "
        "starting."
    );

    QMessageBox box(parent);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(QCoreApplication::translate("Gui::Shell", titleText));
    box.setText(QCoreApplication::translate("Gui::Shell", bodyText));
    box.setStandardButtons(QMessageBox::Ok);
    box.exec();
}

ParameterGrp::handle ShellManager::windowStateGroup() const
{
    if (isClassicActive()) {
        return App::GetApplication().GetParameterGroupByPath(
            "User parameter:BaseApp/Preferences/MainWindow"
        );
    }
    return App::GetApplication().GetUserParameter().GetGroup(ModernShellPath);
}

ParameterGrp::handle ShellManager::dockWindowsGroup() const
{
    if (isClassicActive()) {
        return App::GetApplication().GetUserParameter().GetGroup("BaseApp/MainWindow/DockWindows");
    }
    const std::string path = std::string(ModernShellPath) + "/DockWindows";
    return App::GetApplication().GetUserParameter().GetGroup(path.c_str());
}

ParameterGrp::handle ShellManager::modernLayoutGroup(ToolBarPresenter::LayoutGroup group) const
{
    const std::string path = std::string(ModernShellPath) + "/"
        + ToolBarPresenter::layoutGroupName(group);
    return App::GetApplication().GetUserParameter().GetGroup(path.c_str());
}

void ShellManager::flushUserParameters()
{
    auto& userParam = App::GetApplication().GetUserParameter();
    if (userParam.HasSerializer() && !userParam.IgnoreSave()) {
        userParam.SaveDocument();
    }
}
